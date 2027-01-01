#pragma once

// RespawnAnchorBlock removes itself before exploding. Trace vanilla's sample
// rays against the live level, accepting a first hit on that one block only.
// No temporary world edits, and cover between the player and anchor still counts.
struct AnchorRays121 : CombatRays121 {
    double Exposure(JNIEnv* env, jobject world, jobject entity, const anchoraura::BlockPosition& pos) {
        LocalFrame frame(env, 24);
        if (!frame.ok() || !Ensure(env, world, g_aa121, g_aa121.player)) return -1;
        jobject box = env->CallObjectMethod(entity, bounds);
        if (env->ExceptionCheck() || !box) { env->ExceptionClear(); return -1; }
        double b[6];
        for (int i = 0; i < 6; ++i) {
            b[i] = env->GetDoubleField(box, edges[i]);
            if (env->ExceptionCheck()) { env->ExceptionClear(); return -1; }
        }
        jobject anchor = env->NewObject(g_aa121.pos, g_aa121.posCtor, pos.x, pos.y, pos.z);
        if (env->ExceptionCheck() || !anchor) { env->ExceptionClear(); return -1; }
        jobject end = env->NewObject(g_aa121.vec, g_aa121.vecCtor, pos.x + .5, pos.y + .5, pos.z + .5);
        if (env->ExceptionCheck() || !end) { env->ExceptionClear(); return -1; }
        return anchoraura::SampleExposure(b, [&](double x, double y, double z) -> int {
            LocalFrame ray(env, 8);
            if (!ray.ok()) return -1;
            jobject start = env->NewObject(g_aa121.vec, g_aa121.vecCtor, x, y, z);
            if (env->ExceptionCheck() || !start) { env->ExceptionClear(); return -1; }
            jobject query = env->NewObject(context, ctor, start, end, collider, noFluid, entity);
            if (env->ExceptionCheck() || !query) { env->ExceptionClear(); return -1; }
            jobject hit = env->CallObjectMethod(world, clip, query);
            if (env->ExceptionCheck() || !hit) { env->ExceptionClear(); return -1; }
            // A MISS also carries the end point's BlockPos.
            jobject first = env->CallObjectMethod(hit, hitPos);
            if (env->ExceptionCheck() || !first) { env->ExceptionClear(); return -1; }
            jboolean same = env->CallBooleanMethod(anchor, equals, first);
            if (env->ExceptionCheck()) { env->ExceptionClear(); return -1; }
            return same == JNI_TRUE ? 1 : 0;
        });
    }
};
static AnchorRays121 g_anchorRays121;
