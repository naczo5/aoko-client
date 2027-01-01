#pragma once
// game/ownership.h
// Small thread-safe exclusive ownership table for shared gameplay resources.
// Modules acquire the resource they are about to drive, release it when their
// transaction ends, and metrics/other modules ask the table whether an owner is
// already active instead of duplicating a pile of ad-hoc flags.
//
// There are no permanent lockouts: every acquisition carries a monotonic token,
// reset() clears the whole table on world change / detach, and RAII leases make
// it impossible for an early return to strand a resource. A stale lease whose
// token was superseded by reset() or a new owner is a harmless no-op.

#include "../win_sync.h"

#include <cstdint>

namespace lc {
namespace game {

enum class Resource {
    Hotbar = 0,
    UseItem,
    Attack,
    Look,
    Jump,
    Sneak,
    Forward,
    Back,
    Sprint,
    Count
};

enum class Owner {
    None = 0,
    AutoRod,
    ThrowPot,
    AutoHeal,
    AutoTool,
    AutoTotem,
    AutoCrystal,
    AnchorAura,
    AutoMace,
    KillAura,
    KillAuraBlock,
    FastPlace,
    ChestStealer,
    BlockIn,
    Clutch,
    SpeedBridge,
    WTap,
    Sprint,
    JumpReset,
    Freecam
};

inline const char* ResourceName(Resource resource) {
    switch (resource) {
    case Resource::Hotbar: return "hotbar";
    case Resource::UseItem: return "use-item";
    case Resource::Attack: return "attack";
    case Resource::Look: return "look";
    case Resource::Jump: return "jump";
    case Resource::Sneak: return "sneak";
    case Resource::Forward: return "forward";
    case Resource::Back: return "back";
    case Resource::Sprint: return "sprint";
    default: return "unknown";
    }
}

inline const char* OwnerName(Owner owner) {
    switch (owner) {
    case Owner::AutoRod: return "AutoRod";
    case Owner::ThrowPot: return "ThrowPot";
    case Owner::AutoHeal: return "AutoHeal";
    case Owner::AutoTool: return "AutoTool";
    case Owner::AutoTotem: return "AutoTotem";
    case Owner::AutoCrystal: return "AutoCrystal";
    case Owner::AnchorAura: return "AnchorAura";
    case Owner::AutoMace: return "AutoMace";
    case Owner::KillAura: return "KillAura";
    case Owner::KillAuraBlock: return "KillAuraBlock";
    case Owner::FastPlace: return "FastPlace";
    case Owner::ChestStealer: return "ChestStealer";
    case Owner::BlockIn: return "BlockIn";
    case Owner::Clutch: return "Clutch";
    case Owner::SpeedBridge: return "SpeedBridge";
    case Owner::WTap: return "WTap";
    case Owner::Sprint: return "Sprint";
    case Owner::JumpReset: return "JumpReset";
    case Owner::Freecam: return "Freecam";
    default: return "None";
    }
}

class Ownership {
public:
    class Lease {
    public:
        Lease() : table_(nullptr), resource_(Resource::Count), owner_(Owner::None), token_(0) {}
        Lease(Lease&& other)
            : table_(other.table_), resource_(other.resource_), owner_(other.owner_), token_(other.token_) {
            other.table_ = nullptr;
            other.token_ = 0;
        }
        Lease& operator=(Lease&& other) {
            if (this != &other) {
                release();
                table_ = other.table_;
                resource_ = other.resource_;
                owner_ = other.owner_;
                token_ = other.token_;
                other.table_ = nullptr;
                other.token_ = 0;
            }
            return *this;
        }
        ~Lease() { release(); }

        Lease(const Lease&) = delete;
        Lease& operator=(const Lease&) = delete;

        bool held() const { return table_ != nullptr && token_ != 0; }
        // A live lease object can outlast a reset, even if the same owner
        // has since acquired a new lease. Check the token before writing.
        bool current() const {
            if (!held()) return false;
            LockGuard lock(table_->mutex_);
            const int index = static_cast<int>(resource_);
            return table_->tokens_[index] == token_ && table_->owners_[index] == owner_;
        }
        Resource resource() const { return resource_; }
        Owner owner() const { return owner_; }

        void release() {
            if (table_ && token_ != 0) table_->releaseToken(resource_, owner_, token_);
            table_ = nullptr;
            token_ = 0;
        }

    private:
        friend class Ownership;
        Lease(Ownership* table, Resource resource, Owner owner, std::uint64_t token)
            : table_(table), resource_(resource), owner_(owner), token_(token) {}
        Ownership* table_;
        Resource resource_;
        Owner owner_;
        std::uint64_t token_;
    };

    Ownership() : nextToken_(1) {
        for (int i = 0; i < static_cast<int>(Resource::Count); ++i) {
            owners_[i] = Owner::None;
            tokens_[i] = 0;
        }
    }

    // Acquire the resource for owner. Succeeds when it is free or already held
    // by the same owner. A conflicting owner keeps the resource unchanged.
    bool acquire(Resource resource, Owner owner) {
        if (!Valid(resource) || owner == Owner::None) return false;
        LockGuard lock(mutex_);
        return acquireLocked(resource, owner);
    }

    Lease acquireLease(Resource resource, Owner owner) {
        if (!Valid(resource) || owner == Owner::None) return Lease();
        LockGuard lock(mutex_);
        if (!acquireLocked(resource, owner)) return Lease();
        const int index = static_cast<int>(resource);
        return Lease(this, resource, owner, tokens_[index]);
    }

    bool holds(Resource resource, Owner owner) const {
        if (!Valid(resource)) return false;
        LockGuard lock(mutex_);
        return owners_[static_cast<int>(resource)] == owner;
    }

    Owner ownerOf(Resource resource) const {
        if (!Valid(resource)) return Owner::None;
        LockGuard lock(mutex_);
        return owners_[static_cast<int>(resource)];
    }

    bool release(Resource resource, Owner owner) {
        if (!Valid(resource) || owner == Owner::None) return false;
        LockGuard lock(mutex_);
        const int index = static_cast<int>(resource);
        if (owners_[index] != owner) return false;
        owners_[index] = Owner::None;
        tokens_[index] = 0;
        return true;
    }

    void releaseAll(Owner owner) {
        if (owner == Owner::None) return;
        LockGuard lock(mutex_);
        for (int i = 0; i < static_cast<int>(Resource::Count); ++i) {
            if (owners_[i] == owner) {
                owners_[i] = Owner::None;
                tokens_[i] = 0;
            }
        }
    }

    // World change / detach / remap: release every claim and invalidate all
    // outstanding leases so a late-talked module cannot release a new claim.
    void reset() {
        LockGuard lock(mutex_);
        for (int i = 0; i < static_cast<int>(Resource::Count); ++i) {
            owners_[i] = Owner::None;
            tokens_[i] = 0;
        }
        // Keep nextToken_ monotonic so a lease captured just before reset()
        // can never match a resource reacquired with the same token.
    }

private:
    friend class Lease;
    static bool Valid(Resource resource) {
        const int index = static_cast<int>(resource);
        return index >= 0 && index < static_cast<int>(Resource::Count);
    }

    bool acquireLocked(Resource resource, Owner owner) {
        const int index = static_cast<int>(resource);
        if (owners_[index] != Owner::None && owners_[index] != owner) return false;
        if (owners_[index] == Owner::None) {
            owners_[index] = owner;
            tokens_[index] = nextToken_++;
        }
        return true;
    }

    void releaseToken(Resource resource, Owner owner, std::uint64_t token) {
        if (!Valid(resource)) return;
        LockGuard lock(mutex_);
        const int index = static_cast<int>(resource);
        if (owners_[index] == owner && tokens_[index] == token) {
            owners_[index] = Owner::None;
            tokens_[index] = 0;
        }
    }

    mutable Mutex mutex_;
    Owner owners_[static_cast<int>(Resource::Count)];
    std::uint64_t tokens_[static_cast<int>(Resource::Count)];
    std::uint64_t nextToken_;
};

} // namespace game
} // namespace lc
