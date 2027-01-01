package com.aoko.helper;

import io.netty.channel.Channel;
import io.netty.channel.ChannelHandlerContext;
import io.netty.channel.ChannelInboundHandlerAdapter;
import java.lang.reflect.Field;
import java.lang.reflect.Method;
import java.lang.reflect.Modifier;
import java.util.concurrent.RejectedExecutionException;
import java.util.concurrent.ScheduledFuture;
import java.util.concurrent.TimeUnit;

// Loaded separately from the account helper. Only decoded relative moves for
// one remote player can enter the queue. Netty owns the queue and its timer.
public final class Backtrack extends ChannelInboundHandlerAdapter implements Runnable {
    private static final long MS = 1_000_000L;
    private static final long WATCHDOG = 150 * MS;
    private static final String NAME = "aoko_backtrack";
    private static Backtrack current; // bridge worker, guarded by the class monitor
    private static long resumeAt = System.nanoTime();
    private static Class<?> cachedTargetClass;
    private static Method cachedAlive;
    private static Field cachedPosX, cachedPosY, cachedPosZ, cachedCodec, cachedBase;

    private final Channel channel;
    private final Object connection;
    private final Object player, target;
    private final int id, ownId;
    private final Method alive;
    private final long delay, cooldown;
    private final double minSq, maxSq;
    private final boolean retreat, releaseOnHit;
    private volatile boolean retired, held, failed;
    private volatile String failReason;
    private volatile double[] marker;
    private volatile long sampledAt;
    private volatile double[] local;

    // Event-loop state. x/y/z is the tracked entity position; codecX/Y/Z is the
    // game's VecDeltaCodec base used to decode relative move deltas. They differ
    // after a 1.21.4+ teleport, which moves the entity without resetting its codec.
    private double x, y, z;
    private double codecX, codecY, codecZ;
    private final int scale;
    private Field moveId, delta, steps;
    private Class<?> linearClass, stepClass;
    private Field[] axes, stepAxes;
    private Class<?> positionFlagType;
    private Field positionFlagField;
    private Method positionFlagMethod;
    private boolean positionFlagResolved;
    private ChannelHandlerContext context;
    private final Object[] packets = new Object[64];
    private final long[] deadlines = new long[packets.length];
    private int head, count;
    private ScheduledFuture<?> timer;
    private long wakeAt;
    private long holdStartedAt;

    private static Field field(Class<?> type, String... names) throws NoSuchFieldException {
        for (Class<?> c = type; c != null; c = c.getSuperclass()) {
            for (String name : names) {
                try {
                    Field f = c.getDeclaredField(name);
                    f.setAccessible(true);
                    return f;
                } catch (NoSuchFieldException ignored) {}
            }
        }
        throw new NoSuchFieldException(names[0]);
    }

    private static Object byType(Object parent, String... types) throws ReflectiveOperationException {
        for (Class<?> c = parent.getClass(); c != null; c = c.getSuperclass()) {
            for (Field f : c.getDeclaredFields()) {
                if (Modifier.isStatic(f.getModifiers())) continue;
                for (String type : types) {
                    if (type.equals(f.getType().getSimpleName())) {
                        f.setAccessible(true);
                        return f.get(parent);
                    }
                }
            }
        }
        throw new NoSuchFieldException(types[0]);
    }

    private static Method aliveMethod(Class<?> type) throws NoSuchMethodException {
        for (String name : new String[]{"method_5805", "isAlive", "isEntityAlive", "func_70089_S", "m_48190713"}) {
            try { return type.getMethod(name); } catch (NoSuchMethodException ignored) {}
        }
        throw new NoSuchMethodException("isAlive");
    }

    private static int remoteScale(Class<?> type) {
        for (Class<?> c = type; c != null; c = c.getSuperclass()) {
            switch (c.getSimpleName()) {
                case "class_745": case "OtherClientPlayerEntity": case "RemotePlayer": return 4096;
                case "EntityOtherPlayerMP": case "C_54810664": return 32;
                default: break;
            }
        }
        return 0;
    }

    private static boolean ensureTargetProbe(Class<?> t, int scale, Object target)
            throws ReflectiveOperationException {
        if (cachedTargetClass == t && cachedAlive != null && cachedPosX != null) return true;
        Method aliveM = aliveMethod(t);
        Field px, py, pz, codecF = null, baseF = null;
        if (scale == 32) {
            px = field(t, "serverPosX", "field_70118_ct", "f_16319839");
            py = field(t, "serverPosY", "field_70117_cu", "f_59722398");
            pz = field(t, "serverPosZ", "field_70116_cv", "f_79826809");
        } else {
            codecF = field(t, "field_38931", "trackedPosition", "packetPositionCodec");
            Object codec = codecF.get(target);
            if (codec == null) return false;
            baseF = field(codec.getClass(), "field_39016", "pos", "base");
            Object base = baseF.get(codec);
            if (base == null) return false;
            px = field(base.getClass(), "field_1352", "x");
            py = field(base.getClass(), "field_1351", "y");
            pz = field(base.getClass(), "field_1350", "z");
        }
        cachedAlive = aliveM;
        cachedCodec = codecF;
        cachedBase = baseF;
        cachedPosX = px;
        cachedPosY = py;
        cachedPosZ = pz;
        cachedTargetClass = t;
        return true;
    }

    private Backtrack(Object player, Object target, int id, int scale, Method alive,
                      double x, double y, double z, int delay, int cooldown,
                      double min, double max, boolean retreat, boolean releaseOnHit)
            throws ReflectiveOperationException {
        this.player = player;
        this.target = target;
        this.id = id;
        this.scale = scale;
        this.alive = alive;
        this.x = x;
        this.y = y;
        this.z = z;
        this.codecX = x;
        this.codecY = y;
        this.codecZ = z;
        this.delay = delay * MS;
        this.cooldown = cooldown * MS;
        this.minSq = min * min;
        this.maxSq = max * max;
        this.retreat = retreat;
        this.releaseOnHit = releaseOnHit;
        ownId = field(player.getClass(), "field_5986", "id", "entityId", "field_145783_c", "f_11112215").getInt(player);
        Object listener = byType(player, "class_634", "ClientPlayNetworkHandler", "ClientPacketListener",
                                 "NetHandlerPlayClient", "C_88014908");
        connection = byType(listener, "class_2535", "ClientConnection", "Connection", "NetworkManager", "C_05587068");
        channel = (Channel) byType(connection, "Channel");
    }

    // A null player cancels synchronously from the worker's perspective.
    // Removal and forwarding happen on the same event loop as channelRead.
    public static synchronized double[] poll(Object player, Object target, int id, double px, double py,
            double pz, int delay, int cooldown, double min, double max, boolean retreat,
            boolean releaseOnHit) throws ReflectiveOperationException {
        long now = System.nanoTime();
        Backtrack b = current;
        if (b != null && (b.retired || b.player != player || b.target != target || b.id != id ||
                b.delay != delay * MS || b.cooldown != cooldown * MS || b.minSq != min * min ||
                b.maxSq != max * max || b.retreat != retreat || b.releaseOnHit != releaseOnHit)) {
            b.retireCurrent(now);
            b = null;
        }
        if (player == null || target == null || player == target || now - resumeAt < 0) return null;
        boolean start = b == null;
        if (start) {
            Class<?> targetCls = target.getClass();
            int scale = remoteScale(targetCls);
            if (scale == 0 || !ensureTargetProbe(targetCls, scale, target)) return null;
            if (!Boolean.TRUE.equals(cachedAlive.invoke(target))) return null;
            double tx, ty, tz;
            if (scale == 32) {
                tx = cachedPosX.getInt(target) / 32.0;
                ty = cachedPosY.getInt(target) / 32.0;
                tz = cachedPosZ.getInt(target) / 32.0;
            } else {
                Object codec = cachedCodec.get(target);
                if (codec == null) return null;
                Object base = cachedBase.get(codec);
                if (base == null) return null;
                tx = cachedPosX.getDouble(base);
                ty = cachedPosY.getDouble(base);
                tz = cachedPosZ.getDouble(base);
            }
            double dx = tx - px, dy = ty - py, dz = tz - pz;
            // Allow arming closer than minRange so melee knockback crossing into
            // [minRange, maxRange] is caught on the very first retreating packet.
            if (dx * dx + dy * dy + dz * dz > max * max) return null;
            b = new Backtrack(player, target, id, scale, cachedAlive, tx, ty, tz,
                              delay, cooldown, min, max, retreat, releaseOnHit);
            if (!b.channel.isActive()) return null;
        } else if (!b.channel.isActive() || !Boolean.TRUE.equals(b.alive.invoke(target))) {
            b.retireCurrent(now);
            return null;
        }
        b.local = new double[]{px, py, pz};
        b.sampledAt = now;
        double[] latest = b.marker;
        if (latest != null && !b.inRange(distanceSq(b.local, latest[0], latest[1], latest[2]))) {
            b.retireCurrent(now);
            return null;
        }
        if (start) {
            current = b;
            b.channel.eventLoop().execute(b::install);
        }
        return latest;
    }

    private void install() {
        if (retired || !channel.isActive() || System.nanoTime() - sampledAt >= WATCHDOG) {
            retired = true;
            return;
        }
        try {
            String anchor = null;
            if (channel.pipeline().get("packet_handler") != null) {
                anchor = "packet_handler";
            } else if (connection instanceof io.netty.channel.ChannelHandler) {
                ChannelHandlerContext existing = channel.pipeline().context((io.netty.channel.ChannelHandler) connection);
                if (existing != null) anchor = existing.name();
            }
            if (anchor == null) {
                failReason = "install: packet handler anchor not found";
                failed = retired = true;
                return;
            }
            channel.pipeline().addBefore(anchor, NAME, this);
        } catch (RuntimeException error) {
            failReason = "install: " + error;
            failed = retired = true;
        }
    }

    @Override public void handlerAdded(ChannelHandlerContext ctx) {
        context = ctx;
        schedule(System.nanoTime());
    }

    // Called only from synchronized poll. Start cooldown on the sample that
    // releases the target, even if the worker does not poll again for a while.
    private void retireCurrent(long now) {
        current = null;
        requestRemoval();
        if (held) resumeAt = now + cooldown;
        if (failed) {
            String detail = failReason;
            throw new IllegalStateException(detail != null ? detail : "Backtrack mapping or pipeline unavailable");
        }
    }

    private void requestRemoval() {
        // channelInactive or a barrier may have already detached this
        // handler. Never enqueue work on an old connection after shutdown.
        if (retired) return;
        retired = true;
        if (!channel.isActive()) return;
        try {
            channel.eventLoop().execute(this::remove);
        } catch (RejectedExecutionException closed) {
            // The loop closed between isActive and execute. Its inactive
            // callback discards the queue, which cannot cross channels.
        }
    }

    private void remove() {
        retired = true;
        if (channel.pipeline().context(this) != null) channel.pipeline().remove(this);
    }

    @Override public void handlerRemoved(ChannelHandlerContext ctx) {
        retired = true;
        if (timer != null) {
            timer.cancel(false);
            timer = null;
        }
        ChannelHandlerContext target = ctx != null ? ctx : context;
        try {
            drain(Long.MAX_VALUE, target != null && target.channel().isActive(), target);
        } catch (RuntimeException | Error error) {
            failReason = "handlerRemoved: " + error;
            failed = true;
        } finally {
            marker = null;
            holdStartedAt = 0;
        }
    }

    @Override public void channelInactive(ChannelHandlerContext ctx) {
        drain(Long.MAX_VALUE, false, ctx);
        remove();
        ctx.fireChannelInactive();
    }

    private void drain(long now, boolean forward, ChannelHandlerContext target) {
        Throwable firstError = null;
        while (count > 0 && (now == Long.MAX_VALUE || now - deadlines[head] >= 0)) {
            Object packet = packets[head];
            packets[head] = null;
            head = (head + 1) % packets.length;
            count--;
            if (forward && target != null) {
                try {
                    target.fireChannelRead(packet);
                } catch (RuntimeException | Error error) {
                    if (firstError == null) firstError = error;
                }
            }
        }
        if (count == 0) {
            marker = null;
            holdStartedAt = 0;
        }
        if (firstError instanceof RuntimeException) throw (RuntimeException) firstError;
        if (firstError instanceof Error) throw (Error) firstError;
    }

    private void schedule(long now) {
        long due = sampledAt + WATCHDOG;
        if (count > 0) {
            if (deadlines[head] - due < 0) due = deadlines[head];
            long cap = holdStartedAt + delay + WATCHDOG;
            if (cap - due < 0) due = cap;
        }
        if (timer != null && wakeAt - due <= 0) return;
        if (timer != null) timer.cancel(false);
        wakeAt = due;
        timer = context.executor().schedule(this, Math.max(0, due - now), TimeUnit.NANOSECONDS);
    }

    @Override public void run() {
        timer = null;
        long now = System.nanoTime();
        try {
            if (retired || now - sampledAt >= WATCHDOG || !channel.isActive() ||
                    (count > 0 && now - holdStartedAt >= delay + WATCHDOG)) {
                remove();
                return;
            }
            drain(now, true, context);
            double dist = distanceSq(local, x, y, z);
            if ((held && count == 0) || dist > maxSq || (count > 0 && dist < minSq)) remove();
            else schedule(now);
        } catch (RuntimeException | Error error) {
            failReason = "run: " + error;
            failed = true;
            remove();
            throw error;
        }
    }

    private static double distanceSq(double[] p, double x, double y, double z) {
        x -= p[0]; y -= p[1]; z -= p[2];
        return x * x + y * y + z * z;
    }

    private boolean inRange(double distance) {
        return distance >= minSq && distance <= maxSq;
    }

    private static Field optionalField(Class<?> type, String... names) {
        try {
            return field(type, names);
        } catch (NoSuchFieldException missing) {
            return null;
        }
    }

    private static Method optionalMethod(Class<?> type, String... names) {
        for (String name : names) {
            try {
                return type.getMethod(name);
            } catch (NoSuchMethodException ignored) {}
        }
        return null;
    }

    private static boolean isEntityPositionSync(Class<?> type) {
        switch (type.getSimpleName()) {
            case "class_10264": case "EntityPositionSyncS2CPacket":
            case "ClientboundEntityPositionSyncPacket":
                return true;
            default:
                return false;
        }
    }

    private static boolean isTeleport(Class<?> type) {
        switch (type.getSimpleName()) {
            case "class_2777": case "EntityPositionS2CPacket": case "ClientboundTeleportEntityPacket":
            case "S18PacketEntityTeleport": case "C_14614014":
                return true;
            default:
                return false;
        }
    }

    private static boolean isBundle(Class<?> type) {
        switch (type.getSimpleName()) {
            case "class_8042": case "BundleS2CPacket": case "ClientboundBundlePacket":
                return true;
            default:
                return false;
        }
    }

    private static Object componentValue(Object msg, Class<?> type, String... names)
            throws ReflectiveOperationException {
        Field field = optionalField(type, names);
        if (field != null) return field.get(msg);
        Method method = optionalMethod(type, names);
        if (method != null && method.getParameterCount() == 0) return method.invoke(msg);
        return null;
    }

    private static String constantName(Object value) {
        if (value == null) return "";
        if (value instanceof Enum<?>) return ((Enum<?>) value).name();
        Method method = optionalMethod(value.getClass(), "name");
        if (method != null && method.getParameterCount() == 0) {
            try {
                Object result = method.invoke(value);
                if (result instanceof String) return (String) result;
            } catch (ReflectiveOperationException ignored) {}
        }
        return String.valueOf(value);
    }

    private static boolean isVector(Class<?> type) {
        return optionalField(type, "x", "field_1352") != null &&
               optionalField(type, "y", "field_1351") != null &&
               optionalField(type, "z", "field_1350") != null;
    }

    private static Object positionValue(Object value) throws ReflectiveOperationException {
        if (value == null) return null;
        Class<?> type = value.getClass();
        if (isVector(type)) return value;
        Field field = optionalField(type, "endPosition", "position", "pos", "comp_3148");
        if (field != null) {
            Object nested = field.get(value);
            if (nested != null && isVector(nested.getClass())) return nested;
        }
        Method method = optionalMethod(type, "endPosition", "position", "getPosition", "comp_3148");
        if (method != null && method.getParameterCount() == 0) {
            Object nested = method.invoke(value);
            if (nested != null && isVector(nested.getClass())) return nested;
        }
        Field steps = optionalField(type, "steps");
        if (steps != null) {
            Object children = steps.get(value);
            if (children instanceof Iterable<?>) {
                Object last = null;
                for (Object step : (Iterable<?>) children) last = step;
                if (last != null) return positionValue(last);
            }
        }
        return null;
    }

    private static double coordinate(Object vector, String fieldName, String alias,
                                     String getter) throws ReflectiveOperationException {
        Field field = optionalField(vector.getClass(), fieldName, alias);
        if (field != null) {
            Object value = field.get(vector);
            if (value instanceof Number) return ((Number) value).doubleValue();
        }
        Method method = optionalMethod(vector.getClass(), getter, fieldName);
        if (method != null && method.getParameterCount() == 0) {
            Object value = method.invoke(vector);
            if (value instanceof Number) return ((Number) value).doubleValue();
        }
        return Double.NaN;
    }

    private boolean syncMovement(Object msg, Class<?> type) throws ReflectiveOperationException {
        Object holder = null;
        Field holderField = optionalField(type, "position", "values", "comp_3224");
        if (holderField != null) {
            holder = holderField.get(msg);
        } else {
            Method holderMethod = optionalMethod(type, "position", "values", "comp_3224");
            if (holderMethod != null && holderMethod.getParameterCount() == 0) {
                holder = holderMethod.invoke(msg);
            }
        }
        Object vector = positionValue(holder);
        if (vector == null) return false;
        double nx = coordinate(vector, "x", "field_1352", "getX");
        double ny = coordinate(vector, "y", "field_1351", "getY");
        double nz = coordinate(vector, "z", "field_1350", "getZ");
        if (!Double.isFinite(nx) || !Double.isFinite(ny) || !Double.isFinite(nz)) return false;
        x = nx; y = ny; z = nz;
        codecX = nx; codecY = ny; codecZ = nz;
        return true;
    }

    private boolean entityPositionSyncTarget(Object msg, Class<?> type)
            throws ReflectiveOperationException {
        return field(type, "comp_3223", "id", "entityId", "field_12705", "f_01741962")
            .getInt(msg) == id;
    }

    private boolean teleportTarget(Object msg, Class<?> type)
            throws ReflectiveOperationException {
        return field(type, "comp_3237", "comp_3223", "field_12705", "entityId", "id",
            "field_149458_a", "f_01741962").getInt(msg) == id;
    }

    private boolean teleportMovement(Object msg, Class<?> type)
            throws ReflectiveOperationException {
        Object holder = componentValue(msg, type, "change", "comp_3238");
        if (holder == null) {
            try {
                holder = byType(msg, "PositionMoveRotation", "PlayerPosition", "class_10182");
            } catch (ReflectiveOperationException ignored) {}
        }
        if (holder != null) {
            Object vector = positionValue(holder);
            if (vector == null) return false;
            double nx = coordinate(vector, "x", "field_1352", "getX");
            double ny = coordinate(vector, "y", "field_1351", "getY");
            double nz = coordinate(vector, "z", "field_1350", "getZ");
            if (!Double.isFinite(nx) || !Double.isFinite(ny) || !Double.isFinite(nz)) return false;
            Object relatives = componentValue(msg, type, "relatives", "comp_3239");
            if (!(relatives instanceof Iterable<?>)) return false;
            boolean relX = false, relY = false, relZ = false;
            for (Object relative : (Iterable<?>) relatives) {
                String name = constantName(relative);
                if ("X".equals(name) || "field_12400".equals(name) || "a".equals(name)) relX = true;
                else if ("Y".equals(name) || "field_12398".equals(name) || "b".equals(name)) relY = true;
                else if ("Z".equals(name) || "field_12403".equals(name) || "c".equals(name)) relZ = true;
            }
            x = relX ? x + nx : nx;
            y = relY ? y + ny : ny;
            z = relZ ? z + nz : nz;
            // 1.21.4+ moves the entity without resetting its move codec base.
            return true;
        }
        // 1.21.1 sends absolute doubles; 1.8.9 sends fixed-point ints at the entity scale.
        Field fx = optionalField(type, "x", "field_12703", "posX", "field_149456_b", "f_99499911");
        Field fy = optionalField(type, "y", "field_12702", "posY", "field_149457_c", "f_10860240");
        Field fz = optionalField(type, "z", "field_12701", "posZ", "field_149454_d", "f_84315661");
        if (fx == null || fy == null || fz == null) return false;
        Object vx = fx.get(msg), vy = fy.get(msg), vz = fz.get(msg);
        if (!(vx instanceof Number) || !(vy instanceof Number) || !(vz instanceof Number)) return false;
        double nx = ((Number) vx).doubleValue();
        double ny = ((Number) vy).doubleValue();
        double nz = ((Number) vz).doubleValue();
        Class<?> fxType = fx.getType();
        boolean fixedPoint = fxType == int.class || fxType == short.class || fxType == byte.class;
        if (fixedPoint) {
            nx /= scale; ny /= scale; nz /= scale;
        }
        if (!Double.isFinite(nx) || !Double.isFinite(ny) || !Double.isFinite(nz)) return false;
        x = nx; y = ny; z = nz;
        // 1.8.9 and 1.21.1 teleport handlers also reset the move codec base.
        codecX = nx; codecY = ny; codecZ = nz;
        return true;
    }

    private boolean barrier(Object msg, Class<?> type) throws ReflectiveOperationException {
        switch (type.getSimpleName()) {
            case "class_2743": case "EntityVelocityUpdateS2CPacket": case "ClientboundSetEntityMotionPacket":
            case "S12PacketEntityVelocity": case "C_27971442":
                return releaseOnHit && field(type, "field_12564", "entityId", "id", "entityID",
                    "field_149417_a", "f_60764831").getInt(msg) == ownId;
            case "class_2664": case "ExplosionS2CPacket": case "ClientboundExplodePacket":
            case "S27PacketExplosion": case "C_04411667":
                return releaseOnHit;
            case "class_2716": case "EntitiesDestroyS2CPacket": case "ClientboundRemoveEntitiesPacket":
            case "S13PacketDestroyEntities": case "C_97598839":
                Object ids = field(type, "field_33690", "entityIds", "entityIDs", "field_149100_a", "f_13167514").get(msg);
                if (ids instanceof int[]) {
                    for (int removed : (int[]) ids) if (removed == id) return true;
                    return false;
                }
                if (ids instanceof java.util.Collection<?>) {
                    return ((java.util.Collection<?>) ids).contains(id);
                }
                if (ids instanceof Iterable<?>) {
                    for (Object removed : (Iterable<?>) ids) {
                        if (removed instanceof Number && ((Number) removed).intValue() == id) return true;
                    }
                    return false;
                }
                Method toIntArray = ids == null ? null : optionalMethod(ids.getClass(), "toIntArray");
                if (toIntArray != null && toIntArray.getParameterCount() == 0) {
                    Object array = toIntArray.invoke(ids);
                    if (array instanceof int[]) {
                        for (int removed : (int[]) array) if (removed == id) return true;
                    }
                }
                return false;
            case "class_2708": case "PlayerPositionLookS2CPacket": case "ClientboundPlayerPositionPacket":
            case "S08PacketPlayerPosLook": case "C_24866764":
            case "class_2724": case "PlayerRespawnS2CPacket": case "ClientboundRespawnPacket":
            case "S07PacketRespawn": case "C_04694721":
            case "class_2678": case "GameJoinS2CPacket": case "ClientboundLoginPacket":
            case "S01PacketJoinGame": case "C_47909326":
            case "class_2661": case "DisconnectS2CPacket": case "ClientboundDisconnectPacket":
            case "S40PacketDisconnect": case "class_8588": case "EnterReconfigurationS2CPacket":
            case "ClientboundStartConfigurationPacket":
                return true;
            default: return false;
        }
    }

    private boolean movement(Object msg, Class<?> type) throws ReflectiveOperationException {
        Class<?> base = type.getSuperclass();
        if (base == null) return false;
        switch (base.getSimpleName()) {
            case "class_2684": case "EntityS2CPacket": case "ClientboundMoveEntityPacket":
            case "S14PacketEntity": case "C_48216712": break;
            default: return false;
        }
        if (moveId == null) {
            moveId = field(base, "field_12310", "id", "entityId", "field_149074_a", "f_07982948");
            try {
                delta = field(base, "delta");
            } catch (NoSuchFieldException direct) {
                axes = movementAxes(base);
            }
        }
        return moveId.getInt(msg) == id;
    }

    private static Field[] movementAxes(Class<?> type) throws NoSuchFieldException {
        return new Field[]{
            field(type, "field_12309", "deltaX", "xa", "posX", "field_149072_b", "f_97618032"),
            field(type, "field_12308", "deltaY", "ya", "posY", "field_149073_c", "f_41977547"),
            field(type, "field_12307", "deltaZ", "za", "posZ", "field_149070_d", "f_94944364")
        };
    }

    private Boolean positionFlag(Object msg, Class<?> type) throws ReflectiveOperationException {
        if (!positionFlagResolved || positionFlagType != type) {
            positionFlagResolved = true;
            positionFlagType = type;
            positionFlagField = optionalField(type, "hasPos", "positionChanged", "field_20849");
            positionFlagMethod = positionFlagField == null
                ? optionalMethod(type, "hasPosition", "isPositionChanged", "method_22826") : null;
        }
        if (positionFlagField != null) {
            Object value = positionFlagField.get(msg);
            if (value instanceof Boolean) return (Boolean) value;
        }
        if (positionFlagMethod != null && positionFlagMethod.getParameterCount() == 0) {
            Object value = positionFlagMethod.invoke(msg);
            if (value instanceof Boolean) return (Boolean) value;
        }
        return null;
    }

    private void advance(Object msg) throws ReflectiveOperationException {
        // Rotation-only move packets carry no position update and must not touch
        // either the tracked entity position or the move codec base.
        if (Boolean.FALSE.equals(positionFlag(msg, msg.getClass()))) return;
        Object value = delta == null ? msg : delta.get(msg);
        if (value == null) return;
        // 26.3 wraps the offsets in VecDelta. Each step is relative to the
        // previous endpoint. Never advance the game's own position codec.
        Class<?> vc = value.getClass();
        if (delta != null && vc.getSimpleName().equals("Stepped")) {
            if (steps == null) steps = field(vc, "steps");
            for (Object step : (Iterable<?>) steps.get(value)) {
                Class<?> sc = step.getClass();
                if (stepAxes == null || stepClass != sc) {
                    stepAxes = movementAxes(sc);
                    stepClass = sc;
                }
                applyDelta(step, stepAxes);
            }
        } else {
            if (axes == null || (delta != null && linearClass != vc)) {
                try {
                    axes = movementAxes(vc);
                    linearClass = vc;
                } catch (NoSuchFieldException noAxes) {
                    if (delta != null) return; // Zero/empty VecDelta (e.g. rotation-only packet)
                    throw noAxes;
                }
            }
            applyDelta(value, axes);
        }
    }

    private void applyDelta(Object value, Field[] fields) throws IllegalAccessException {
        double nx = decode(codecX, fields[0].getInt(value));
        double ny = decode(codecY, fields[1].getInt(value));
        double nz = decode(codecZ, fields[2].getInt(value));
        codecX = nx; codecY = ny; codecZ = nz;
        x = nx; y = ny; z = nz;
    }

    private double decode(double base, int delta) {
        return delta == 0 ? base : (Math.round(base * scale) + delta) / (double) scale;
    }

    private boolean hold(Object msg, long now) throws ReflectiveOperationException {
        Class<?> type = msg.getClass();
        if (retired || now - sampledAt >= WATCHDOG ||
                (count > 0 && now - holdStartedAt >= delay + WATCHDOG)) {
            remove();
            return false;
        }
        if (isBundle(type)) return holdBundle(msg, type, now);
        boolean sync = isEntityPositionSync(type);
        boolean teleport = isTeleport(type);
        if (sync) {
            if (!entityPositionSyncTarget(msg, type)) return false;
        } else if (teleport) {
            if (!teleportTarget(msg, type)) return false;
        } else if (barrier(msg, type)) {
            remove();
            return false;
        }
        if (!sync && !teleport && !movement(msg, type)) return false;
        double oldX = x, oldY = y, oldZ = z;
        if (sync) {
            if (!syncMovement(msg, type)) {
                // Unknown sync shape: release older updates before it instead of
                // letting a full-position correction jump ahead of them.
                remove();
                return false;
            }
        } else if (teleport) {
            if (!teleportMovement(msg, type)) {
                // Unknown teleport shape: keep order by releasing older updates first.
                remove();
                return false;
            }
        } else {
            advance(msg);
        }
        return decideAndQueue(msg, now, oldX, oldY, oldZ);
    }

    private boolean holdBundle(Object msg, Class<?> type, long now)
            throws ReflectiveOperationException {
        // Never queue an entire ClientboundBundlePacket: servers bundle health,
        // other-entity, pairing, and lifecycle traffic alongside moves. If a
        // bundle touches the target or carries a barrier, flush older held
        // target updates in order and let the bundle pass through atomically.
        boolean[] target = new boolean[1];
        if (!scanBundle(msg, type, target) || target[0]) {
            remove();
            return false;
        }
        return false;
    }

    private boolean scanBundle(Object bundle, Class<?> type, boolean[] target)
            throws ReflectiveOperationException {
        Object children = componentValue(bundle, type, "field_41876", "packets",
            "subPackets", "getPackets");
        if (!(children instanceof Iterable<?>)) return false;
        for (Object child : (Iterable<?>) children) {
            if (child == null) continue;
            Class<?> childType = child.getClass();
            if (isBundle(childType)) {
                if (!scanBundle(child, childType, target)) return false;
            } else if (isEntityPositionSync(childType)) {
                if (!entityPositionSyncTarget(child, childType)) continue;
                target[0] = true;
                if (!syncMovement(child, childType)) return false;
            } else if (isTeleport(childType)) {
                if (!teleportTarget(child, childType)) continue;
                target[0] = true;
                if (!teleportMovement(child, childType)) return false;
            } else if (barrier(child, childType)) {
                return false;
            } else if (movement(child, childType)) {
                target[0] = true;
                advance(child);
            }
        }
        return true;
    }

    private boolean decideAndQueue(Object msg, long now, double oldX, double oldY, double oldZ) {
        double[] p = local;
        double before = distanceSq(p, oldX, oldY, oldZ);
        double after = distanceSq(p, x, y, z);
        boolean moved = x != oldX || y != oldY || z != oldZ;
        // Compare target positions before and after the update against the same
        // local position: walking backwards alone cannot arm a hold, and sprinting
        // forward to chase a retreating target still sees them moving away.
        boolean away = after > before + 0.001;
        if (after > maxSq || count == packets.length || (retreat && moved && !away && count > 0)) {
            remove();
            return false;
        }
        if (after < minSq) {
            if (count > 0) remove();
            return false;
        }
        if (count == 0 && (!moved || (retreat && !away))) return false;
        int tail = (head + count) % packets.length;
        boolean first = count == 0;
        packets[tail] = msg;
        deadlines[tail] = now + delay;
        if (first) holdStartedAt = now;
        count++;
        try {
            schedule(now);
        } catch (RuntimeException failedSchedule) {
            // The caller forwards this packet on failure. Leave only the
            // preceding packets for handlerRemoved to flush.
            packets[tail] = null;
            count--;
            if (first) holdStartedAt = 0;
            throw failedSchedule;
        }
        held = true;
        marker = new double[]{x, y, z};
        return true;
    }

    @Override public void channelRead(ChannelHandlerContext ctx, Object msg) {
        try {
            if (hold(msg, System.nanoTime())) return;
        } catch (ReflectiveOperationException | RuntimeException | LinkageError error) {
            failReason = "channelRead(" + (msg != null ? msg.getClass().getSimpleName() : "null") + "): " + error;
            failed = true;
            remove();
        }
        ctx.fireChannelRead(msg);
    }
}
