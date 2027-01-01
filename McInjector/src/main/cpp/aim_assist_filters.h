#pragma once

#include "bridge_config.h"
#include "jni_core/lookup.h"
#include <cctype>
#include <chrono>

namespace lc {
namespace aimassist {

inline bool FriendListed(const std::string& list, const std::string& name) {
    const char* separators = ",; \t\r\n";
    for (size_t pos = list.find_first_not_of(separators); pos != std::string::npos;) {
        const size_t end = list.find_first_of(separators, pos);
        const size_t length = (end == std::string::npos ? list.size() : end) - pos;
        if (length == name.size()) {
            size_t i = 0;
            while (i < length && std::tolower((unsigned char)list[pos+i]) ==
                   std::tolower((unsigned char)name[i])) ++i;
            if (i == length) return true;
        }
        if (end == std::string::npos) break;
        pos = list.find_first_not_of(separators, end);
    }
    return false;
}

// Only advertise checks that positively passed. Missing mappings and JNI
// failures leave the corresponding bit unset. Other modules still see the player.
inline int PassedFilters(JNIEnv* env, jobject self, jobject other, const SharedConfig& cfg,
                         const std::string& name, double distance, bool modern) {
    if (!cfg.aimAssist || !self || !other || distance > 12.0) return 0;
    int passed = 0;
    if (cfg.aimAssistIgnoreFriends && !FriendListed(cfg.aimAssistFriends, name)) passed |= 8;
    if (!cfg.aimAssistIgnoreTeams && !cfg.aimAssistIgnoreInvisible && !cfg.aimAssistVisibleOnly)
        return passed;

    // The overlay worker resolves its own methods, independently of combat ticks.
    static thread_local jmethodID team = nullptr, sight = nullptr, invisible = nullptr;
    static thread_local std::chrono::steady_clock::time_point nextRetry;
    const bool needTeam = cfg.aimAssistIgnoreTeams && !team;
    const bool needInvisible = cfg.aimAssistIgnoreInvisible && !invisible;
    const bool needSight = cfg.aimAssistVisibleOnly && !sight;
    if (needTeam || needInvisible || needSight) {
        const auto now = std::chrono::steady_clock::now();
        if (now >= nextRetry) {
            jclass player = env->GetObjectClass(self);
            if (!player) { env->ExceptionClear(); nextRetry = now + std::chrono::seconds(1); return passed; }
            jclass target = env->GetObjectClass(other);
            if (!target) { env->ExceptionClear(); env->DeleteLocalRef(player); nextRetry = now + std::chrono::seconds(1); return passed; }
            if (modern) {
                const std::initializer_list<const char*> entities = {
                    "(Lnet/minecraft/entity/Entity;)Z", "(Lnet/minecraft/class_1297;)Z",
                    "(Lnet/minecraft/world/entity/Entity;)Z" };
                if (needTeam)
                    EnsureMethodIDAnySig(env, player, &team, {"isTeammate", "method_5737", "isAlliedTo"}, entities);
                if (needSight)
                    EnsureMethodIDAnySig(env, player, &sight, {"canSee", "method_6057", "hasLineOfSight"}, entities);
                if (needInvisible)
                    EnsureMethodIDAnySig(env, target, &invisible, {"isInvisible", "method_5767"}, {"()Z"});
            } else {
                if (needTeam)
                    EnsureMethodIDAnySig(env, player, &team, {"isOnSameTeam", "func_142014_c"},
                        {"(Lnet/minecraft/entity/EntityLivingBase;)Z"});
                if (needSight)
                    EnsureMethodIDAnySig(env, player, &sight, {"canEntityBeSeen", "func_70685_l"},
                        {"(Lnet/minecraft/entity/Entity;)Z"});
                if (needInvisible)
                    EnsureMethodIDAnySig(env, target, &invisible, {"isInvisible", "func_82150_aj"}, {"()Z"});
            }
            env->DeleteLocalRef(target);
            env->DeleteLocalRef(player);
            if ((cfg.aimAssistIgnoreTeams && !team) ||
                (cfg.aimAssistIgnoreInvisible && !invisible) ||
                (cfg.aimAssistVisibleOnly && !sight)) {
                nextRetry = now + std::chrono::seconds(1);
            }
        }
    }
    if (cfg.aimAssistIgnoreTeams && team) {
        jboolean same = env->CallBooleanMethod(self, team, other);
        if (env->ExceptionCheck()) env->ExceptionClear();
        else if (!same) passed |= 1;
    }
    if (cfg.aimAssistIgnoreInvisible && invisible) {
        jboolean hidden = env->CallBooleanMethod(other, invisible);
        if (env->ExceptionCheck()) env->ExceptionClear();
        else if (!hidden) passed |= 2;
    }
    if (cfg.aimAssistVisibleOnly && sight) {
        jboolean visible = env->CallBooleanMethod(self, sight, other);
        if (env->ExceptionCheck()) env->ExceptionClear();
        else if (visible) passed |= 4;
    }
    return passed;
}

} // namespace aimassist
} // namespace lc
