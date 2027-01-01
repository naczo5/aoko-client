package com.aoko.helper;

import io.netty.bootstrap.Bootstrap;
import io.netty.bootstrap.ServerBootstrap;
import io.netty.channel.Channel;
import io.netty.channel.ChannelHandlerContext;
import io.netty.channel.ChannelInboundHandlerAdapter;
import io.netty.channel.local.LocalAddress;
import io.netty.channel.local.LocalChannel;
import io.netty.channel.local.LocalEventLoopGroup;
import io.netty.channel.local.LocalServerChannel;
import java.util.concurrent.LinkedBlockingQueue;
import java.util.concurrent.TimeUnit;

// Real event loop and pipeline, with small Minecraft-shaped fixtures.
public final class BacktrackTest {
    static final class Connection { Channel channel; }
    static final class ClientPacketListener { Connection connection = new Connection(); }
    static final class Player {
        int id = 1;
        ClientPacketListener connection = new ClientPacketListener();
    }
    static final class Vec3 { double x = 3, y = 64, z = 0; }
    static final class VecDeltaCodec { Vec3 base = new Vec3(); }
    public static final class RemotePlayer {
        VecDeltaCodec packetPositionCodec = new VecDeltaCodec();
        boolean live = true;
        public boolean isAlive() { return live; }
    }
    public static final class EntityOtherPlayerMP {
        int serverPosX = 96, serverPosY = 2048, serverPosZ;
        public boolean isEntityAlive() { return true; }
    }
    // 1.21 intermediary and legacy Calamus use the same packet shapes
    // with different field names, scales and connection types.
    static final class class_2535 { Channel channel; }
    static final class class_634 { class_2535 connection = new class_2535(); }
    static final class YarnLocal { int field_5986 = 1; class_634 listener = new class_634(); }
    static final class class_243 { double field_1352 = -3, field_1351 = 64, field_1350; }
    static final class class_7422 { class_243 field_39016 = new class_243(); }
    public static final class class_745 {
        class_7422 field_38931 = new class_7422();
        public boolean method_5805() { return true; }
    }
    static class class_2684 { int field_12310 = 7; short field_12309 = -512, field_12308, field_12307; }
    static final class class_2685 extends class_2684 {}
    static final class C_05587068 { Channel channel; }
    static final class C_88014908 { C_05587068 connection = new C_05587068(); }
    static final class CalamusLocal { int f_11112215 = 1; C_88014908 listener = new C_88014908(); }
    public static final class C_54810664 {
        int f_16319839 = -96, f_59722398 = 2048, f_79826809;
        public boolean m_48190713() { return true; }
    }
    static class C_48216712 { int f_07982948 = 7; byte f_97618032 = -4, f_41977547, f_94944364; }
    static final class C_47499961 extends C_48216712 {}
    static class S14PacketEntity { int entityId = 7; byte posX = 8, posY, posZ; }
    static final class LegacyMove extends S14PacketEntity {}
    static class ClientboundMoveEntityPacket { int entityId; short xa, ya, za; }
    static final class Move extends ClientboundMoveEntityPacket {
        Move(int id, int x) { entityId = id; xa = (short) x; }
    }
    static final class Modern263 {
        static class ClientboundMoveEntityPacket {
            int entityId = 7;
            Object delta;
            boolean hasPos = true;
        }
        static final class Move extends ClientboundMoveEntityPacket {
            Move(Object value) { delta = value; }
            Move(Object value, boolean hasPos) { delta = value; this.hasPos = hasPos; }
        }
        static final class Linear {
            short xa = 512, ya, za;
            Linear() {}
            Linear(short x, short y, short z) { xa = x; ya = y; za = z; }
        }
        static final class ZeroLinear {
            short xa, ya, za;
        }
        static final class EmptyDelta {}
        static final class DeltaStep {
            short xa = 256, ya = 128, za = -256;
        }
        static final class Stepped {
            final Iterable<DeltaStep> steps = java.util.Arrays.asList(new DeltaStep(), new DeltaStep());
        }
    }
    static final class ClientboundSetEntityMotionPacket { int id = 1; }
    enum Relative { X, Y, Z, Y_ROT, X_ROT, DELTA_X, DELTA_Y, DELTA_Z }
    static final class PositionMoveRotation {
        Vector position = new Vector();
    }
    static final class ClientboundTeleportEntityPacket {
        int id = 7;
        PositionMoveRotation change = new PositionMoveRotation();
        java.util.Set<Relative> relatives = java.util.Collections.emptySet();
        ClientboundTeleportEntityPacket() {}
        ClientboundTeleportEntityPacket(int id, double x, double y, double z, Relative... relative) {
            this.id = id;
            change.position.x = x;
            change.position.y = y;
            change.position.z = z;
            if (relative.length > 0) {
                relatives = java.util.EnumSet.copyOf(java.util.Arrays.asList(relative));
            }
        }
    }
    enum PositionFlag { X, Y, Z, Y_ROT, X_ROT, DELTA_X, DELTA_Y, DELTA_Z }
    static final class class_2777 {
        int comp_3237 = 7;
        PositionValues comp_3238 = new PositionValues();
        java.util.Set<PositionFlag> comp_3239 = java.util.EnumSet.noneOf(PositionFlag.class);
    }
    static final class S18PacketEntityTeleport {
        int entityId = 7;
        int posX = 128, posY = 2048, posZ;
    }
    static final class C_14614014 {
        int f_01741962 = 7;
        int f_99499911 = 128, f_10860240 = 2048, f_84315661;
    }
    static final class Legacy121 {
        static final class EntityPositionS2CPacket {
            int entityId = 7;
            double x = 3.5, y = 64, z;
            EntityPositionS2CPacket(double x) { this.x = x; }
        }
    }
    static final class ClientboundPlayerPositionPacket {}
    static final class ClientboundRespawnPacket {}
    static final class ClientboundBundlePacket {
        final Iterable<Object> packets;
        ClientboundBundlePacket(Object... packets) { this.packets = java.util.Arrays.asList(packets); }
    }
    static final class S13PacketDestroyEntities { int[] entityIDs = {7}; }
    static final class Vector { double x = 3.5, y = 64, z; }
    static final class Path { Vector endPosition = new Vector(); }
    static final class ClientboundEntityPositionSyncPacket {
        int id = 7;
        Path position = new Path();
        ClientboundEntityPositionSyncPacket(double x) { position.endPosition.x = x; }
    }
    static final class PositionValues { Vector position = new Vector(); }
    static final class EntityPositionSyncS2CPacket {
        int comp_3223 = 7;
        PositionValues values = new PositionValues();
        EntityPositionSyncS2CPacket(double x) { values.position.x = x; }
    }
    static final class IntListFixture {
        private final int[] values;
        IntListFixture(int... values) { this.values = values; }
        public int[] toIntArray() { return values; }
    }
    static final class EntitiesDestroyS2CPacket {
        final IntListFixture entityIds = new IntListFixture(7);
    }
    static final class ClientboundRemoveEntitiesPacket {
        final java.util.Collection<Integer> entityIds;
        ClientboundRemoveEntitiesPacket(Integer... ids) {
            entityIds = java.util.Arrays.asList(ids);
        }
    }

    private final Player me = new Player();
    private final RemotePlayer target = new RemotePlayer();
    private final LinkedBlockingQueue<Object> received = new LinkedBlockingQueue<>();
    private Channel channel;

    private void waitLoop() throws Exception {
        channel.eventLoop().submit(() -> {}).sync();
    }

    private double[] sample(Object entity, int delay, boolean retreat) throws Exception {
        double[] pos = Backtrack.poll(me, entity, 7, 0, 64, 0, delay, 0, 2, 4.5, retreat, true);
        waitLoop();
        return pos;
    }

    private void send(Object... packets) throws Exception {
        channel.eventLoop().submit(() -> {
            for (Object msg : packets) channel.pipeline().fireChannelRead(msg);
        }).sync();
    }

    private void expect(Object... packets) throws Exception {
        for (Object msg : packets) {
            Object actual = received.poll(2, TimeUnit.SECONDS);
            if (actual != msg) throw new AssertionError("Expected " + msg + ", received " + actual);
        }
        assert received.isEmpty() : "unexpected extra packet";
    }

    private void checkMappings(Object player, Object entity, Object packet) throws Exception {
        Backtrack.poll(player, entity, 7, 0, 64, 0, 500, 0, 2, 4.5, true, true);
        waitLoop();
        send(packet);
        double[] pos = Backtrack.poll(player, entity, 7, 0, 64, 0, 500, 0, 2, 4.5, true, true);
        assert pos != null && pos[0] == -3.125 && pos[1] == 64 && pos[2] == 0;
        sample(null, 500, true);
        expect(packet);
    }

    private void run() throws Exception {
        // Warm the Netty scheduling and reflection paths before measuring
        // live worker deadlines on slow JVMs.
        sample(target, 500, true);
        sample(null, 500, true);
        Object linear = new Modern263.Move(new Modern263.Linear());
        Object stepped = new Modern263.Move(new Modern263.Stepped());
        Object rotEmpty = new Modern263.Move(new Modern263.EmptyDelta(), false);
        Object rotNull = new Modern263.Move(null, false);
        sample(target, 500, true);
        send(rotEmpty, rotNull);
        expect(rotEmpty, rotNull);
        send(linear, rotEmpty, stepped, rotNull, linear);
        expect();
        double[] endpoint = sample(target, 500, true);
        assert endpoint != null && endpoint[0] == 3.375 && endpoint[1] == 64.0625 && endpoint[2] == -0.125;
        sample(null, 500, true);
        expect(linear, rotEmpty, stepped, rotNull, linear);

        // Minecraft 26.3 sends EntityPositionSync for ground-state changes and
        // periodic player movement. A retreating target's sync is delayed like
        // any other position update instead of flushing the queue.
        Object sync263 = new ClientboundEntityPositionSyncPacket(3.5);
        sample(target, 500, true);
        send(sync263);
        expect();
        double[] syncMarker = sample(target, 500, true);
        assert syncMarker != null && syncMarker[0] == 3.5 && syncMarker[1] == 64 && syncMarker[2] == 0;
        sample(null, 500, true);
        expect(sync263);

        // 1.21.y-26.2 EntityPositionSync carries the absolute position in values.
        Object syncOld = new EntityPositionSyncS2CPacket(3.25);
        sample(target, 500, true);
        send(syncOld);
        expect();
        double[] oldSyncMarker = sample(target, 500, true);
        assert oldSyncMarker != null && oldSyncMarker[0] == 3.25;
        sample(null, 500, true);
        expect(syncOld);

        // Moving towards the local player must not start a hold, but the new
        // absolute base is kept for the next delta packet.
        Object closerSync = new ClientboundEntityPositionSyncPacket(2.5);
        sample(target, 500, true);
        send(closerSync);
        expect(closerSync);
        assert sample(target, 500, true) == null;
        Object followDelta = new Move(7, 1024);
        send(followDelta);
        expect();
        double[] followMarker = sample(target, 500, true);
        assert followMarker != null && followMarker[0] == 2.75;
        sample(null, 500, true);
        expect(followDelta);

        // An unrecognized sync shape flushes older held updates before forwarding.
        ClientboundEntityPositionSyncPacket badSync = new ClientboundEntityPositionSyncPacket(3.5);
        badSync.position = null;
        Object holdA = new Move(7, 1024), holdB = new Move(7, 512);
        sample(target, 500, true);
        send(holdA, badSync);
        expect(holdA, badSync);

        // Held delta -> target absolute sync -> held delta keeps packet order.
        Object interleavedSync = new ClientboundEntityPositionSyncPacket(3.5);
        sample(target, 500, true);
        send(holdA, interleavedSync, holdB);
        expect();
        double[] interleavedMarker = sample(target, 500, true);
        assert interleavedMarker != null && interleavedMarker[0] == 3.625;
        sample(null, 500, true);
        expect(holdA, interleavedSync, holdB);

        // Sync packets for other entities pass through without disturbing a hold.
        ClientboundEntityPositionSyncPacket otherSync = new ClientboundEntityPositionSyncPacket(5.0);
        otherSync.id = 8;
        sample(target, 500, true);
        send(holdA, otherSync, holdB);
        expect(otherSync);
        double[] syncedMarker = sample(target, 500, true);
        assert syncedMarker != null && syncedMarker[0] == 3.375;
        sample(null, 500, true);
        expect(holdA, holdB);

        // Target teleports update the tracked base and queue in order with older
        // held updates instead of flushing the queue.
        Object tpAbs = new ClientboundTeleportEntityPacket(7, 3.5, 64, 0);
        sample(target, 500, true);
        send(holdA, tpAbs);
        expect();
        double[] tpMarker = sample(target, 500, true);
        assert tpMarker != null && tpMarker[0] == 3.5 && tpMarker[1] == 64 && tpMarker[2] == 0;
        sample(null, 500, true);
        expect(holdA, tpAbs);

        // Relative teleport flags add to the tracked position per axis; axes
        // without a relative flag stay absolute.
        Object tpRelative = new ClientboundTeleportEntityPacket(7, 0.5, 63.5, 0, Relative.X);
        sample(target, 500, true);
        send(tpRelative);
        expect();
        double[] relativeMarker = sample(target, 500, true);
        assert relativeMarker != null && relativeMarker[0] == 3.5 &&
            relativeMarker[1] == 63.5 && relativeMarker[2] == 0;
        sample(null, 500, true);
        expect(tpRelative);

        Object tpAllRelative = new ClientboundTeleportEntityPacket(
            7, 1, -1, 0, Relative.X, Relative.Y, Relative.Z);
        sample(target, 500, true);
        send(tpAllRelative);
        expect();
        double[] allRelativeMarker = sample(target, 500, true);
        assert allRelativeMarker != null && allRelativeMarker[0] == 4 &&
            allRelativeMarker[1] == 63 && allRelativeMarker[2] == 0;
        sample(null, 500, true);
        expect(tpAllRelative);

        // Yarn intermediary field names and PositionFlag relativities work too.
        class_2777 yarnTp = new class_2777();
        yarnTp.comp_3238.position.x = 0.5;
        yarnTp.comp_3239.add(PositionFlag.X);
        sample(target, 500, true);
        send(yarnTp);
        expect();
        double[] yarnMarker = sample(target, 500, true);
        assert yarnMarker != null && yarnMarker[0] == 3.5 &&
            yarnMarker[1] == 64 && yarnMarker[2] == 0;
        sample(null, 500, true);
        expect(yarnTp);

        // 1.21.1 teleports carry absolute doubles and also reset the move codec.
        Object oldTp = new Legacy121.EntityPositionS2CPacket(3.5);
        sample(target, 500, true);
        send(oldTp);
        expect();
        double[] oldTpMarker = sample(target, 500, true);
        assert oldTpMarker != null && oldTpMarker[0] == 3.5;
        Object oldTpFollow = new Move(7, 2048);
        send(oldTpFollow);
        expect();
        double[] oldTpFollowMarker = sample(target, 500, true);
        assert oldTpFollowMarker != null && oldTpFollowMarker[0] == 4.0;
        sample(null, 500, true);
        expect(oldTp, oldTpFollow);

        // Teleports for other entities pass through without disturbing a hold.
        Object otherTp = new ClientboundTeleportEntityPacket(8, 3.8, 64, 0);
        sample(target, 500, true);
        send(holdA, otherTp, holdB);
        expect(otherTp);
        double[] otherTpMarker = sample(target, 500, true);
        assert otherTpMarker != null && otherTpMarker[0] == 3.375;
        sample(null, 500, true);
        expect(holdA, holdB);

        // An unrecognized teleport shape flushes older held updates first.
        ClientboundTeleportEntityPacket badTp = new ClientboundTeleportEntityPacket(7, 3.5, 64, 0);
        badTp.change = null;
        sample(target, 500, true);
        send(holdA, badTp);
        expect(holdA, badTp);

        // Moving towards the local player must not start a hold; the teleport
        // endpoint is tracked while the next delta uses the unchanged codec base.
        Object closerTp = new ClientboundTeleportEntityPacket(7, 2.5, 64, 0);
        sample(target, 500, true);
        send(closerTp);
        expect(closerTp);
        assert sample(target, 500, true) == null;
        Object afterTp = new Move(7, 2048);
        send(afterTp);
        expect();
        double[] afterTpMarker = sample(target, 500, true);
        assert afterTpMarker != null && afterTpMarker[0] == 3.5;
        sample(null, 500, true);
        expect(afterTp);

        // 1.21.4+ teleports move the entity without resetting its move codec
        // base. The following delta must decode against the pre-teleport base.
        Object teleportThenMoveTp = new ClientboundTeleportEntityPacket(7, 4, 64, 0);
        sample(target, 500, true);
        send(teleportThenMoveTp);
        expect();
        double[] teleportBaseMarker = sample(target, 500, true);
        assert teleportBaseMarker != null && teleportBaseMarker[0] == 4;
        Object teleportFollow = new Move(7, 6144); // codec base 3 + 1.5 = 4.5
        send(teleportFollow);
        expect();
        double[] teleportFollowMarker = sample(target, 500, true);
        assert teleportFollowMarker != null && teleportFollowMarker[0] == 4.5;
        sample(null, 500, true);
        expect(teleportThenMoveTp, teleportFollow);

        // Rotation-only target moves after a modern teleport do not reset the
        // tracked entity position or the move codec base.
        Object teleportRotTp = new ClientboundTeleportEntityPacket(7, 4, 64, 0);
        sample(target, 500, true);
        send(teleportRotTp);
        expect();
        double[] teleportRotMarker = sample(target, 500, true);
        assert teleportRotMarker != null && teleportRotMarker[0] == 4;
        Object teleportRotMove = new Modern263.Move(new Modern263.ZeroLinear(), false);
        send(teleportRotMove);
        expect();
        double[] teleportRotAfter = sample(target, 500, true);
        assert teleportRotAfter != null && teleportRotAfter[0] == 4;
        Object teleportRotFollow = new Modern263.Move(
            new Modern263.Linear((short) 6144, (short) 0, (short) 0));
        send(teleportRotFollow);
        expect();
        double[] teleportRotFollowMarker = sample(target, 500, true);
        assert teleportRotFollowMarker != null && teleportRotFollowMarker[0] == 4.5;
        sample(null, 500, true);
        expect(teleportRotTp, teleportRotMove, teleportRotFollow);

        // Entity removals flush only when they name the tracked target. The
        // primitive toIntArray fallback and ordinary Collection both work.
        Object destroyFallback = new EntitiesDestroyS2CPacket();
        sample(target, 500, true);
        send(holdA, destroyFallback);
        expect(holdA, destroyFallback);
        Object destroyOther = new ClientboundRemoveEntitiesPacket(8);
        sample(target, 500, true);
        send(holdA, destroyOther, holdB);
        expect(destroyOther);
        double[] keptMarker = sample(target, 500, true);
        assert keptMarker != null && keptMarker[0] == 3.375;
        sample(null, 500, true);
        expect(holdA, holdB);
        Object destroyTarget = new ClientboundRemoveEntitiesPacket(7);
        sample(target, 500, true);
        send(holdA, destroyTarget);
        expect(holdA, destroyTarget);

        Object other = new Move(8, 1024), sound = new Object();
        Object a = new Move(7, 1024), b = new Move(7, 512), turn = new Move(7, -512);
        sample(target, 500, true);
        Object bundle = new ClientboundBundlePacket(other, sound);
        send(a, other, b, bundle, sound);
        expect(other, bundle, sound);
        double[] pos = sample(target, 500, true);
        assert pos[0] == 3.375 && pos[1] == 64 && pos[2] == 0;
        send(turn);
        expect(a, b, turn);
        assert channel.pipeline().get("aoko_backtrack") == null;

        // Bundles carrying any target update (or nested barrier) flush older
        // held updates in order and pass through atomically without delaying
        // unrelated bundled packets.
        Object bundleMove = new ClientboundBundlePacket(other, a);
        sample(target, 500, true);
        send(a, bundleMove);
        expect(a, bundleMove);
        assert sample(target, 500, true) == null;

        Object nestedBundle = new ClientboundBundlePacket(sound, new ClientboundBundlePacket(b));
        sample(target, 500, true);
        send(a, nestedBundle);
        expect(a, nestedBundle);

        Object bundleSync = new ClientboundBundlePacket(other, sync263);
        sample(target, 500, true);
        send(a, bundleSync);
        expect(a, bundleSync);

        Object bundleTp = new ClientboundBundlePacket(other, tpAbs);
        sample(target, 500, true);
        send(a, bundleTp);
        expect(a, bundleTp);

        Object closerBundle = new ClientboundBundlePacket(new Move(7, -1024));
        sample(target, 500, true);
        send(closerBundle);
        expect(closerBundle);
        assert sample(target, 500, true) == null;

        // Any reset barrier inside a nested bundle flushes older held updates
        // before the whole bundle is forwarded.
        Object barrierBundle = new ClientboundBundlePacket(
            other, new ClientboundBundlePacket(new ClientboundPlayerPositionPacket()));
        sample(target, 500, true);
        send(a, barrierBundle);
        expect(a, barrierBundle);

        for (Object stop : new Object[]{new ClientboundSetEntityMotionPacket(),
                new ClientboundPlayerPositionPacket(), new ClientboundRespawnPacket(),
                new S13PacketDestroyEntities()}) {
            sample(target, 500, true);
            send(a, b, stop);
            expect(a, b, stop);
        }

        sample(target, 500, true);
        send(turn);
        expect(turn);
        send(a, b);
        sample(null, 500, true);
        expect(a, b);
        Backtrack.poll(me, target, 7, 0, 64, 0, 500, 100, 2, 4.5, false, true);
        waitLoop();
        send(turn);
        expect();
        target.live = false;
        Backtrack.poll(me, target, 7, 0, 64, 0, 500, 100, 2, 4.5, false, true);
        waitLoop();
        expect(turn);
        target.live = true;
        // A paused worker must not restart the cooldown after it resumes.
        Thread.sleep(110);
        sample(target, 500, true);
        assert channel.pipeline().get("aoko_backtrack") != null;
        send(a);
        EntityOtherPlayerMP legacy = new EntityOtherPlayerMP();
        sample(legacy, 500, true);
        expect(a);
        LegacyMove old = new LegacyMove();
        send(old);
        assert sample(legacy, 500, true)[0] == 3.25;
        sample(null, 500, true);
        expect(old);

        // 1.8.9 S18 teleports carry fixed-point ints at the legacy entity scale
        // and reset the server position used for following deltas.
        S18PacketEntityTeleport legacyTp = new S18PacketEntityTeleport();
        sample(legacy, 500, true);
        send(legacyTp);
        expect();
        double[] legacyTpMarker = sample(legacy, 500, true);
        assert legacyTpMarker != null && legacyTpMarker[0] == 4.0 &&
            legacyTpMarker[1] == 64 && legacyTpMarker[2] == 0;
        Object legacyTpFollow = new LegacyMove();
        send(legacyTpFollow);
        expect();
        double[] legacyTpFollowMarker = sample(legacy, 500, true);
        assert legacyTpFollowMarker != null && legacyTpFollowMarker[0] == 4.25;
        sample(null, 500, true);
        expect(legacyTp, legacyTpFollow);

        // Calamus synthetic field aliases resolve the same teleport packet.
        C_14614014 legacyAliasTp = new C_14614014();
        sample(legacy, 500, true);
        send(legacyAliasTp);
        expect();
        double[] legacyAliasMarker = sample(legacy, 500, true);
        assert legacyAliasMarker != null && legacyAliasMarker[0] == 4.0;
        sample(null, 500, true);
        expect(legacyAliasTp);

        YarnLocal yarn = new YarnLocal();
        yarn.listener.connection.channel = channel;
        checkMappings(yarn, new class_745(), new class_2685());
        CalamusLocal calamus = new CalamusLocal();
        calamus.listener.connection.channel = channel;
        checkMappings(calamus, new C_54810664(), new C_47499961());

        sample(target, 500, true);
        Object far = new Move(7, 8192);
        send(a, far);
        expect(a, far);
        sample(target, 500, true);
        Object[] burst = new Object[65];
        for (int i = 0; i < burst.length; ++i) burst[i] = new Move(7, 32);
        send(burst);
        expect(burst);

        // Local movement alone cannot arm a hold. The next local sample
        // also releases a held target that has moved out of range.
        sample(target, 500, true);
        Backtrack.poll(me, target, 7, -0.5, 64, 0, 500, 0, 2, 4.5, true, true);
        send(turn);
        expect(turn);
        send(a);
        expect();
        Backtrack.poll(me, target, 7, -2, 64, 0, 500, 0, 2, 4.5, true, true);
        waitLoop();
        expect(a);

        // Chasing forward while the target retreats must still hold their retreat.
        sample(target, 500, true);
        Backtrack.poll(me, target, 7, 0.5, 64, 0, 500, 0, 2, 4.5, true, true);
        waitLoop();
        send(a);
        expect();
        sample(null, 500, true);
        expect(a);

        // Close melee starts (< minRange) stay armed and hold once knockback crosses minRange.
        Backtrack.poll(me, target, 7, 1.5, 64, 0, 500, 0, 2, 4.5, true, true);
        waitLoop();
        assert channel.pipeline().get("aoko_backtrack") != null;
        Object closeStep = new Move(7, 1024); // 3.0 -> 3.25 (dist 1.75 < 2.0)
        Object crossMin = new Move(7, 2048);  // 3.25 -> 3.75 (dist 2.25 >= 2.0)
        send(closeStep);
        expect(closeStep);
        send(crossMin);
        expect();
        sample(null, 500, true);
        expect(crossMin);

        // Knockback is optional. The first release starts a real cooldown.
        Backtrack.poll(me, target, 7, 0, 64, 0, 500, 100, 2, 4.5, true, false);
        waitLoop();
        Object velocity = new ClientboundSetEntityMotionPacket();
        send(a, velocity);
        expect(velocity);
        sample(null, 500, true);
        expect(a);
        sample(target, 500, true);
        send(b);
        expect(b);
        Thread.sleep(110);

        sample(target, 40, true);
        long start = System.nanoTime();
        send(a, b);
        expect(a, b);
        assert System.nanoTime() - start >= 39_000_000L;
        waitLoop();
        assert channel.pipeline().get("aoko_backtrack") == null;
        sample(target, 500, true);
        send(a);
        expect(a); // lost worker heartbeat
        waitLoop();
        assert channel.pipeline().get("aoko_backtrack") == null;

        // Continuous arrivals cannot keep a queue past delay + WATCHDOG (150 ms).
        sample(target, 60, true);
        long capStart = System.nanoTime();
        Object step1 = new Move(7, 256);
        send(step1);
        Object got1 = null;
        boolean capRemoved = false;
        int extraSent = 0;
        long lastSample = capStart;
        while (!capRemoved && System.nanoTime() - capStart < 500_000_000L) {
            Thread.sleep(25);
            long nowNs = System.nanoTime();
            // Keep worker heartbeat fresh (every 60 ms) while below the cap so
            // WATCHDOG (150 ms) cannot be what triggers removal.
            if (nowNs - lastSample >= 60_000_000L && nowNs - capStart < 200_000_000L) {
                sample(target, 60, true);
                lastSample = nowNs;
            }
            send(new Move(7, 16));
            extraSent++;
            if (got1 == null) {
                got1 = received.peek();
            }
            if (nowNs - capStart >= 200_000_000L &&
                channel.pipeline().get("aoko_backtrack") == null) {
                capRemoved = true;
            }
        }
        long capElapsed = System.nanoTime() - capStart;
        assert got1 == step1 : "continuous arrivals must not hold step1 past cap";
        assert extraSent >= 6 : "expected continuous arrivals past cap, sent=" + extraSent;
        assert capRemoved : "hold cap (delay + WATCHDOG) must remove handler despite live arrivals";
        assert capElapsed >= 200_000_000L && capElapsed < 400_000_000L :
            "unexpected cap elapsed ns=" + capElapsed;
        sample(null, 500, true);
        waitLoop();
        received.clear();

        sample(target, 500, true);
        send(a);
        channel.close().sync();
        waitLoop();
        expect(); // a disconnected channel cannot replay into a new session
    }

    public static void main(String[] args) throws Exception {
        BacktrackTest test = new BacktrackTest();
        LocalEventLoopGroup group = new LocalEventLoopGroup(1);
        try {
            LocalAddress address = new LocalAddress("backtrack-test");
            new ServerBootstrap().group(group).channel(LocalServerChannel.class)
                .childHandler(new ChannelInboundHandlerAdapter()).bind(address).sync();
            test.channel = new Bootstrap().group(group).channel(LocalChannel.class)
                .handler(new ChannelInboundHandlerAdapter()).connect(address).sync().channel();
            test.channel.pipeline().addLast("packet_handler", new ChannelInboundHandlerAdapter() {
                @Override public void channelRead(ChannelHandlerContext ctx, Object msg) {
                    test.received.add(msg);
                }
            });
            test.me.connection.connection.channel = test.channel;
            test.run();
        } finally {
            group.shutdownGracefully(0, 2, TimeUnit.SECONDS).sync();
        }
        // A downstream exception while draining must not strand remaining queued
        // packets or leave the marker latched.
        final boolean[] throwOnce = {true};
        final Object[] afterThrow = new Object[1];
        LocalEventLoopGroup errGroup = new LocalEventLoopGroup(1);
        try {
            LocalAddress errAddr = new LocalAddress("backtrack-err-test");
            new ServerBootstrap().group(errGroup).channel(LocalServerChannel.class)
                .childHandler(new ChannelInboundHandlerAdapter()).bind(errAddr).sync();
            Channel errCh = new Bootstrap().group(errGroup).channel(LocalChannel.class)
                .handler(new ChannelInboundHandlerAdapter()).connect(errAddr).sync().channel();
            errCh.pipeline().addLast("packet_handler", new ChannelInboundHandlerAdapter() {
                @Override public void channelRead(ChannelHandlerContext ctx, Object msg) {
                    if (throwOnce[0]) {
                        throwOnce[0] = false;
                        throw new RuntimeException("boom");
                    }
                    afterThrow[0] = msg;
                }
            });
            Player errMe = new Player();
            errMe.connection.connection.channel = errCh;
            RemotePlayer errTarget = new RemotePlayer();
            Backtrack.poll(errMe, errTarget, 7, 0, 64, 0, 500, 0, 2, 4.5, true, true);
            errCh.eventLoop().submit(() -> {}).sync();
            Object p1 = new Move(7, 1024), p2 = new Move(7, 512);
            errCh.eventLoop().submit(() -> {
                errCh.pipeline().fireChannelRead(p1);
                errCh.pipeline().fireChannelRead(p2);
            }).sync();
            Backtrack.poll(null, null, 0, 0, 0, 0, 0, 0, 0, 0, false, false);
            errCh.eventLoop().submit(() -> {}).sync();
            assert afterThrow[0] == p2 : "second queued packet must still drain after exception";
            errCh.close().sync();
        } finally {
            errGroup.shutdownGracefully(0, 2, TimeUnit.SECONDS).sync();
        }

        // Native shutdown may run after the channel event loop has exited.
        Backtrack.poll(null, null, 0, 0, 0, 0, 0, 0, 0, 0, false, false);
        System.out.println("Backtrack tests passed");
    }
}
