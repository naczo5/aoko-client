#pragma once

struct CombatRays121 {
    jclass context = nullptr;
    jobject collider = nullptr, noFluid = nullptr;
    jmethodID ctor = nullptr, clip = nullptr, bounds = nullptr, hitPos = nullptr, equals = nullptr;
    jfieldID edges[6] = {};
    bool ready = false;
    jobject outline = nullptr, block = nullptr;
    jmethodID side = nullptr, type = nullptr, location = nullptr;
    jfieldID coordinates[3] = {};

    void Clear(JNIEnv* env) {
        DeleteGlobalRefSafe(env, outline);
        DeleteGlobalRefSafe(env, block);
        DeleteGlobalRefSafe(env, context);
        DeleteGlobalRefSafe(env, collider);
        DeleteGlobalRefSafe(env, noFluid);
        *this = CombatRays121();
    }

    template<class M> bool Ensure(JNIEnv* env, jobject world, const M& m, jclass entity) {
        if (ready) return true;
        if (!entity || !m.hit || !m.pos || !m.box) return false;
        AutoCrystalClass121(env, &context, "net.minecraft.class_3959", "net.minecraft.world.level.ClipContext");
        if (!context) return false;
        const char* blocks[] = {"net.minecraft.class_3959$class_3960", "net.minecraft.world.level.ClipContext$Block", nullptr};
        const char* fluids[] = {"net.minecraft.class_3959$class_242", "net.minecraft.world.level.ClipContext$Fluid", nullptr};
        AutoCrystalConstant121(env, &collider, LoadAutoCrystalClass121(env, blocks), "field_17558", "COLLIDER",
            "Lnet/minecraft/class_3959$class_3960;", "Lnet/minecraft/world/level/ClipContext$Block;");
        AutoCrystalConstant121(env, &noFluid, LoadAutoCrystalClass121(env, fluids), "field_1348", "NONE",
            "Lnet/minecraft/class_3959$class_242;", "Lnet/minecraft/world/level/ClipContext$Fluid;");
        lc::EnsureMethodIDAnySig(env, context, &ctor, {"<init>"}, {
            "(Lnet/minecraft/class_243;Lnet/minecraft/class_243;Lnet/minecraft/class_3959$class_3960;Lnet/minecraft/class_3959$class_242;Lnet/minecraft/class_1297;)V",
            "(Lnet/minecraft/world/phys/Vec3;Lnet/minecraft/world/phys/Vec3;Lnet/minecraft/world/level/ClipContext$Block;Lnet/minecraft/world/level/ClipContext$Fluid;Lnet/minecraft/world/entity/Entity;)V"});
        jclass level = env->GetObjectClass(world);
        if (env->ExceptionCheck() || !level) { env->ExceptionClear(); return false; }
        lc::EnsureMethodIDAnySig(env, level, &clip, {"method_17742", "clip"}, {
            "(Lnet/minecraft/class_3959;)Lnet/minecraft/class_3965;",
            "(Lnet/minecraft/world/level/ClipContext;)Lnet/minecraft/world/phys/BlockHitResult;"});
        lc::EnsureMethodIDAnySig(env, entity, &bounds, {"method_5829", "getBoundingBox"},
            {"()Lnet/minecraft/class_238;", "()Lnet/minecraft/world/phys/AABB;"});
        lc::EnsureMethodIDAnySig(env, m.hit, &hitPos, {"method_17777", "getBlockPos"},
            {"()Lnet/minecraft/class_2338;", "()Lnet/minecraft/core/BlockPos;"});
        lc::EnsureMethodID(env, m.pos, &equals, {"equals"}, "(Ljava/lang/Object;)Z");
        const char* yarn[] = {"field_1323", "field_1322", "field_1321", "field_1320", "field_1325", "field_1324"};
        const char* named[] = {"minX", "minY", "minZ", "maxX", "maxY", "maxZ"};
        for (int i = 0; i < 6; ++i) {
            lc::EnsureFieldID(env, m.box, &edges[i], {yarn[i], named[i]}, "D");
            if (!edges[i]) return false;
        }
        ready = collider && noFluid && ctor && clip && bounds && hitPos && equals;
        return ready;
    }

    // Return the game's own hit, preserving the actual face and fractional
    // coordinates on partial blocks. A MISS may carry the expected BlockPos.
    template<class M> jobject Click(JNIEnv* env, jobject world, jobject self, const M& m,
            const autocrystal::Position& eyes, const autocrystal::Angles& look,
            double reach, jobject expected, jobject face) {
        if (!ready) return nullptr;
        if (!outline || !block || !type || !side) {
            const char* shapes[] = {"net.minecraft.class_3959$class_3960", "net.minecraft.world.level.ClipContext$Block", nullptr};
            const char* types[] = {"net.minecraft.class_239$class_240", "net.minecraft.world.phys.HitResult$Type", nullptr};
            AutoCrystalConstant121(env, &outline, LoadAutoCrystalClass121(env, shapes), "field_17559", "OUTLINE",
                "Lnet/minecraft/class_3959$class_3960;", "Lnet/minecraft/world/level/ClipContext$Block;");
            AutoCrystalConstant121(env, &block, LoadAutoCrystalClass121(env, types), "field_1332", "BLOCK",
                "Lnet/minecraft/class_239$class_240;", "Lnet/minecraft/world/phys/HitResult$Type;");
            lc::EnsureMethodIDAnySig(env, m.hit, &type, {"method_17783", "getType"},
                {"()Lnet/minecraft/class_239$class_240;", "()Lnet/minecraft/world/phys/HitResult$Type;"});
            lc::EnsureMethodIDAnySig(env, m.hit, &side, {"method_17780", "getDirection"},
                {"()Lnet/minecraft/class_2350;", "()Lnet/minecraft/core/Direction;"});
            if (!outline || !block || !type || !side) return nullptr;
        }
        jobject from = nullptr;
        jobject to = nullptr;
        jobject query = nullptr;
        jobject hit = nullptr;
        jobject kind = nullptr;
        jobject first = nullptr;
        jobject direction = nullptr;
        auto cleanup = [&](bool keepHit) {
            if (direction) env->DeleteLocalRef(direction);
            if (first) env->DeleteLocalRef(first);
            if (kind) env->DeleteLocalRef(kind);
            if (hit && !keepHit) env->DeleteLocalRef(hit);
            if (query) env->DeleteLocalRef(query);
            if (to) env->DeleteLocalRef(to);
            if (from) env->DeleteLocalRef(from);
        };
        const autocrystal::Position end = autocrystal::RayEnd(eyes, look, reach);
        from = env->NewObject(m.vec, m.vecCtor, eyes.x, eyes.y, eyes.z);
        if (env->ExceptionCheck() || !from) { env->ExceptionClear(); cleanup(false); return nullptr; }
        to = env->NewObject(m.vec, m.vecCtor, end.x, end.y, end.z);
        if (env->ExceptionCheck() || !to) { env->ExceptionClear(); cleanup(false); return nullptr; }
        query = env->NewObject(context, ctor, from, to, outline, noFluid, self);
        if (env->ExceptionCheck() || !query) { env->ExceptionClear(); cleanup(false); return nullptr; }
        hit = env->CallObjectMethod(world, clip, query);
        if (env->ExceptionCheck() || !hit) { env->ExceptionClear(); cleanup(false); return nullptr; }
        kind = env->CallObjectMethod(hit, type);
        if (env->ExceptionCheck() || !env->IsSameObject(kind, block)) { env->ExceptionClear(); cleanup(false); return nullptr; }
        first = env->CallObjectMethod(hit, hitPos);
        if (env->ExceptionCheck() || !first) { env->ExceptionClear(); cleanup(false); return nullptr; }
        const jboolean same = env->CallBooleanMethod(expected, equals, first);
        if (env->ExceptionCheck() || !same) { env->ExceptionClear(); cleanup(false); return nullptr; }
        direction = env->CallObjectMethod(hit, side);
        if (env->ExceptionCheck() || !direction) { env->ExceptionClear(); cleanup(false); return nullptr; }
        if (!face || env->IsSameObject(direction, face)) {
            cleanup(true);
            return hit;
        }
        cleanup(false);
        return nullptr;
    }

    // Carry the actual vanilla contact point into the client drain. A ray
    // through the edge of a visible face can be far from its center.
    template<class M> bool ReadHitPoint(JNIEnv* env, const M& m, jobject hit,
                                        autocrystal::Position& point) {
        lc::EnsureMethodIDAnySig(env, m.hit, &location, {"method_17784", "getPos", "getLocation"},
            {"()Lnet/minecraft/class_243;", "()Lnet/minecraft/world/phys/Vec3;"});
        if (!location) return false;
        jobject vec = env->CallObjectMethod(hit, location);
        if (env->ExceptionCheck() || !vec) { env->ExceptionClear(); return false; }
        const char* yarn[] = {"field_1352", "field_1351", "field_1350"};
        const char* named[] = {"x", "y", "z"};
        double* out[] = {&point.x, &point.y, &point.z};
        for (int i = 0; i < 3; ++i) {
            lc::EnsureFieldID(env, m.vec, &coordinates[i], {yarn[i], named[i]}, "D");
            if (!coordinates[i]) { env->DeleteLocalRef(vec); return false; }
            *out[i] = env->GetDoubleField(vec, coordinates[i]);
            if (env->ExceptionCheck() || !std::isfinite(*out[i])) {
                env->ExceptionClear();
                env->DeleteLocalRef(vec);
                return false;
            }
        }
        env->DeleteLocalRef(vec);
        return true;
    }

    // Check whether a direct ray from `eyes` to `point` hits `expected` (and
    // `face` when non-null) within `reach`, without requiring the player's
    // current rotation to already point there. Used to skip occluded or
    // unreachable cells before switching hotbar slots.
    template<class M> bool CanHitBlockFace(JNIEnv* env, jobject world, jobject self, const M& m,
            const autocrystal::Position& eyes, const autocrystal::Position& point,
            double reach, jobject expected, jobject face) {
        if (!ready) return false;
        const double distSq = autocrystal::DistanceSquared(eyes, point);
        if (!std::isfinite(distSq) || distSq > reach * reach) return false;
        const autocrystal::Angles aim = autocrystal::AnglesTo(eyes, point);
        jobject hit = Click(env, world, self, m, eyes, aim, reach, expected, face);
        if (!hit) return false;
        env->DeleteLocalRef(hit);
        return true;
    }

    bool ReadBox(JNIEnv* env, jobject entity, double b[6]) const {
        jobject box = env->CallObjectMethod(entity, bounds);
        if (env->ExceptionCheck() || !box) {
            env->ExceptionClear();
            if (box) env->DeleteLocalRef(box);
            return false;
        }
        for (int i = 0; i < 6; ++i) {
            b[i] = env->GetDoubleField(box, edges[i]);
            if (env->ExceptionCheck() || !std::isfinite(b[i])) {
                env->ExceptionClear();
                env->DeleteLocalRef(box);
                return false;
            }
        }
        env->DeleteLocalRef(box);
        return true;
    }
};
