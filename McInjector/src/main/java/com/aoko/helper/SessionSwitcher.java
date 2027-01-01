package com.aoko.helper;

import java.lang.reflect.Constructor;
import java.lang.reflect.Field;
import java.lang.reflect.Method;
import java.lang.reflect.Modifier;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Comparator;
import java.util.List;
import java.util.Optional;
import java.util.UUID;
import java.util.concurrent.CompletableFuture;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.Executor;
import java.util.concurrent.ForkJoinPool;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.function.Supplier;

/**
 * Version-adaptive Minecraft session/user swap and server join for the Aoko bridges.
 *
 * <p>Names are only fast paths. The resolver validates class structure, constructor
 * shape and the current field value before it permits a write, and unknown or
 * ambiguous layouts fail closed instead of writing to a guessed field. Covered
 * families: 1.8.9 vanilla {@code Session}, 1.8.9 Forge SRG, 1.21.x Fabric/Yarn
 * {@code Session} and the {@code User} class of official-name 26.x clients. Server
 * joins use Minecraft's own ConnectScreen / GuiConnecting path, never an
 * account-gated menu.</p>
 *
 * <p>Return protocol: {@code "ok"} or {@code "ok:<detail>"} on success,
 * {@code "error:<code>"} where {@code code} is one of {@code invalid_session_data},
 * {@code in_world}, {@code unsupported_session_constructor},
 * {@code session_write_not_observed}, {@code session_state_failed},
 * {@code session_thread_unavailable}, {@code game_thread_timeout},
 * {@code no_launch_session}, {@code invalid_address}, {@code no_session},
 * {@code connect_path_not_found},
 * or a {@code describeThrowable} chain. Access tokens are never logged.</p>
 *
 * <p>Embedded as bytes in {@code jni_core/session_switcher.inc} by
 * {@code McInjector/gen_java_helper.sh}; keep the class Java 8 bytecode compatible.</p>
 */
public final class SessionSwitcher {
    private static Object launchSession;
    private static Object minecraftInstance;
    private static Class<?> minecraftClass;
    private static Field sessionField;
    private static Class<?> sessionClass;
    private static Method getUsername;
    private static Method getPlayerId;
    private static Field playerField;
    private static Field worldField;
    private static Field screenField;
    private static Method getSessionMethod;
    private static Method getToken;
    private static Method setScreenMethod;
    private static Method scheduleMethod;
    // Hard session guards (26.x/1.8.9). A custom menu can keep a display world/player
    // loaded; only a live connection, integrated server, game mode or pending connection
    // means the accounts are in use by a world.
    private static Method getConnectionMethod;
    private static Method hasSingleplayerServerMethod;
    private static Method getSingleplayerServerMethod;
    private static Field gameModeField;
    private static Field pendingConnectionField;
    // Modern account-scoped state derived from Minecraft.user (26.x).
    private static Field servicesField;
    private static Field profileFutureField;
    private static Field userApiServiceField;
    private static Field userPropertiesFutureField;
    private static Field playerSocialManagerField;
    private static Field remoteFriendListUpdateHandlerField;
    private static Field telemetryManagerField;
    private static Field profileKeyPairManagerField;
    private static Field reportingContextField;
    private static Field proxyField;
    private static Method getProxyMethod;
    private static Field gameDirectoryField;
    private static Field offlineDeveloperModeField;
    private static Method isOfflineDeveloperModeMethod;
    // External account mods that intercept Minecraft.getUser()/getGameProfile() cache
    // their active user in a static field (In-Game Account Switcher's swappedUser).
    private static Field externalSwappedUserField;
    private static boolean externalSwappedUserResolved;
    private static String hintedMcClass;
    private static String hintedSessionClass;
    private static String hintedConnectClass;
    // Stored for signature fidelity with the native discovery hints. Address objects
    // are always built through the validated createServerAddress path.
    private static String hintedServerAddressClass;
    private static String hintedServerDataClass;
    private static volatile boolean ready;
    // Guards the armed flag and the nativeDrain call. Disarm takes this monitor
    // so it returns only after an in-flight drain has finished and no later
    // callback can enter native code.
    private static final Object nativeDrainLock = new Object();
    private static volatile boolean nativeDrainArmed = true;

    private SessionSwitcher() {}

    /** Optional dot-name hints supplied by native discovery. Resets the ready cache. */
    public static synchronized void hint(String mcClassName, String sessionClassName) {
        if (mcClassName != null && !mcClassName.isEmpty()) hintedMcClass = mcClassName;
        if (sessionClassName != null && !sessionClassName.isEmpty()) hintedSessionClass = sessionClassName;
        externalSwappedUserResolved = false;
        externalSwappedUserField = null;
        // Warm-load runs on the discovery pass, before external account mods can
        // replace the session. Remember the launcher account here instead of waiting
        // for the first user command, so restoreSession restores the real launch
        // account after an external switch/logout.
        rememberLaunchSession();
        ready = false;
    }

    /** Optional connect-path hints supplied by native discovery. */
    public static synchronized void hintConnect(
            String connectClassName, String serverAddressClassName, String serverDataClassName) {
        if (connectClassName != null && !connectClassName.isEmpty()) hintedConnectClass = connectClassName;
        if (serverAddressClassName != null && !serverAddressClassName.isEmpty())
            hintedServerAddressClass = serverAddressClassName;
        if (serverDataClassName != null && !serverDataClassName.isEmpty())
            hintedServerDataClass = serverDataClassName;
    }

    public static synchronized String init() {
        try {
            if (ready) return "ok";

            Class<?> mcClass = findMinecraftClass();
            if (mcClass == null) return "Minecraft class not found";

            minecraftInstance = findMinecraftInstance(mcClass);
            if (minecraftInstance == null) return "Minecraft instance is null";
            minecraftClass = mcClass;
            screenField = findScreenField(mcClass);
            setScreenMethod = findSetScreenMethod(mcClass, screenField);

            sessionField = findNamedSessionField(mcClass);
            if (sessionField == null) {
                sessionClass = findSessionClass();
                if (sessionClass != null) {
                    sessionField = findFieldOfType(mcClass, sessionClass);
                }
            }
            if (sessionField == null) sessionField = discoverSessionField(mcClass, minecraftInstance);
            if (sessionField == null) return "validated session/user field not found on Minecraft";

            sessionField.setAccessible(true);
            try {
                Field modifiersField = Field.class.getDeclaredField("modifiers");
                modifiersField.setAccessible(true);
                modifiersField.setInt(sessionField, sessionField.getModifiers() & ~Modifier.FINAL);
            } catch (Throwable ignored) {}
            sessionClass = sessionField.getType();
            if (!looksLikeSessionClass(sessionClass)) {
                return "session/user field failed structural validation";
            }

            getUsername = findValueMethod(sessionClass,
                    new String[]{"getUsername", "getName", "func_111285_a", "m_46001946", "method_1676", "c"},
                    new String[]{"user", "name"});
            getPlayerId = findValueMethod(sessionClass,
                    new String[]{"getPlayerID", "getUuid", "getUuidOrNull", "getProfileId",
                            "func_148255_b", "m_27174212", "method_44717", "b", "a"},
                    new String[]{"uuid", "profile", "player", "id"});
            getToken = findValueMethod(sessionClass,
                    new String[]{"getToken", "getAccessToken", "func_148254_d", "m_50076801",
                            "method_1674", "d"},
                    new String[]{"token"});

            getSessionMethod = findSessionGetter(mcClass, sessionClass);
            playerField = findWorldStateField(mcClass, true);
            worldField = findWorldStateField(mcClass, false);
            resolveGuardProbes(mcClass);
            resolveModernStateFields(mcClass);
            resolveExternalAccountBridge();
            scheduleMethod = findScheduleMethod(mcClass);

            Object current = readSessionValue();
            if (current != null && !sessionClass.isInstance(current)) {
                return "current session/user is null or has an unexpected type";
            }
            if (current == null && (launchSession == null || !sessionClass.isInstance(launchSession))) {
                return "current session/user is null or has an unexpected type";
            }
            if (launchSession == null || !sessionClass.isInstance(launchSession)) {
                launchSession = current;
            }

            ready = true;
            return "ok";
        } catch (Throwable t) {
            ready = false;
            return "init failed: " + describeThrowable(t);
        }
    }

    public static synchronized String setSession(String name, String uuid, String token) {
        String initResult = init();
        if (!ready) return "error:" + initResult;
        if (isBlank(name) || isBlank(uuid) || isBlank(token)) return "error:invalid_session_data";
        if (isInWorld()) return "error:in_world";

        try {
            final Object replacement = createSession(name, uuid, token);
            if (replacement == null) return "error:unsupported_session_constructor";
            String outcome = applySessionChange(replacement, name, uuid, token);
            if (!"ok".equals(outcome)) return outcome;
            return "ok:" + readUsername();
        } catch (Throwable t) {
            return "error:" + describeThrowable(t);
        }
    }

    public static synchronized String restoreSession() {
        String initResult = init();
        if (!ready) return "error:" + initResult;
        if (isInWorld()) return "error:in_world";
        if (launchSession == null || !sessionClass.isInstance(launchSession)) {
            return "error:no_launch_session";
        }

        try {
            String name = readString(getUsername, launchSession);
            String uuid = readString(getPlayerId, launchSession);
            String token = readString(getToken, launchSession);
            String outcome = applySessionChange(launchSession, name, uuid, token);
            if (!"ok".equals(outcome)) return outcome;
            return "ok:" + readUsername();
        } catch (Throwable t) {
            return "error:" + describeThrowable(t);
        }
    }

    /**
     * Builds the modern account-scoped state, then swaps user and every derived
     * field on the client thread in one claimed handoff. Returns "ok" or an error
     * string. Tokens never enter a failure message.
     */
    private static String applySessionChange(final Object replacement, String name,
                                             String uuidText, String token) {
        if (scheduleMethod == null) return "error:session_thread_unavailable";
        final ModernState state;
        try {
            state = buildModernState(replacement, name, uuidText, token);
        } catch (Throwable t) {
            return "error:session_state_failed";
        }

        final String[] failure = new String[1];
        final Field[] stateFields = state.fieldsFor(minecraftClass);
        final Object[] previous = new Object[stateFields.length];
        final Object[] previousExternal = new Object[1];
        try {
            for (int i = 0; i < stateFields.length; i++) previous[i] = stateFields[i].get(minecraftInstance);
            if (externalSwappedUserField != null) previousExternal[0] = externalSwappedUserField.get(null);
        } catch (Throwable t) {
            disposeModernState(state);
            return "error:" + describeThrowable(t);
        }

        Handoff result = runOnGameThread(() -> {
            try {
                // Re-check after scheduling: the user may have joined a world.
                if (isInWorld()) {
                    failure[0] = "in_world";
                    disposeModernState(state);
                    return;
                }
                for (int i = 0; i < stateFields.length; i++) {
                    Object value = state.valueFor(stateFields[i]);
                    stateFields[i].set(minecraftInstance, value);
                }
                if (externalSwappedUserField != null) {
                    externalSwappedUserField.set(null, replacement);
                }
                if (sessionField.get(minecraftInstance) != replacement) {
                    failure[0] = "session_write_not_observed";
                    rollback(stateFields, previous, previousExternal);
                    disposeModernState(state);
                    return;
                }
                if (getSessionMethod != null) {
                    Object observed = getSessionMethod.invoke(minecraftInstance);
                    if (observed != replacement) {
                        failure[0] = "session_write_not_observed";
                        rollback(stateFields, previous, previousExternal);
                        disposeModernState(state);
                        return;
                    }
                }
                finishModernState(state, previous, stateFields);
            } catch (Throwable t) {
                rollback(stateFields, previous, previousExternal);
                disposeModernState(state);
                failure[0] = describeThrowable(t);
            }
        });

        // Only a successful cancellation transfers cleanup back to the caller.
        if (result == Handoff.CANCELLED || result == Handoff.UNAVAILABLE) disposeModernState(state);
        if (result != Handoff.DONE) return result.error;
        if (failure[0] != null) return "error:" + failure[0];
        return "ok";
    }

    private static void rollback(Field[] fields, Object[] previous, Object[] previousExternal) {
        for (int i = 0; i < fields.length; i++) {
            try { fields[i].set(minecraftInstance, previous[i]); } catch (Throwable ignored) {}
        }
        if (externalSwappedUserField != null) {
            try { externalSwappedUserField.set(null, previousExternal[0]); } catch (Throwable ignored) {}
        }
    }

    public static synchronized String joinServer(String host, int port) {
        if (isBlank(host) || host.trim().length() > 256 || port < 1 || port > 65535) {
            return "error:invalid_address";
        }
        host = host.trim();
        String initResult = init();
        if (!ready) return "error:" + initResult;

        try {
            // The client's own connector reads the session while it logs in: 1.8.9 does
            // `mc.getSession().getProfile()` on the "Server Connector" thread, modern
            // clients read the user's profile id the same way. A null session there is an
            // NPE inside the game's thread, not something the join can recover from, so
            // refuse the connect instead of handing the client a null it will crash on.
            Object session = sessionField == null ? null : readSessionValue();
            if (session == null) return "error:no_session";
        } catch (Throwable t) {
            return "error:" + describeThrowable(t);
        }

        try {
            if (scheduleMethod == null) return "error:session_thread_unavailable";
            final String connectHost = host;
            final int connectPort = port;
            final String[] failure = new String[1];
            Handoff result = runOnGameThread(() -> {
                try {
                    if (!connectNow(connectHost, connectPort)) {
                        failure[0] = "connect_path_not_found";
                    }
                } catch (Throwable t) {
                    failure[0] = describeThrowable(t);
                }
            });
            if (result != Handoff.DONE) return result.error;
            if (failure[0] != null) return "error:" + failure[0];
            return "ok:" + host + ":" + port;
        } catch (Throwable t) {
            return "error:" + describeThrowable(t);
        }
    }

    /** {@code "ok|username|uuid|inWorld|ready"} or {@code "error|message|false|false"}. */
    public static synchronized String getSessionInfo() {
        String initResult = init();
        if (!ready) return "error|" + initResult + "|false|false";
        try {
            return "ok|" + readUsername() + "|" + readUuid() + "|" + isInWorld() + "|true";
        } catch (Throwable t) {
            return "error|" + describeThrowable(t) + "|false|false";
        }
    }

    public static synchronized boolean isReady() {
        return ready || "ok".equals(init());
    }

    private static Object findMinecraftInstance(Class<?> mcClass) throws Exception {
        Field singleton = findStaticFieldOfType(mcClass, mcClass);
        if (singleton != null) {
            singleton.setAccessible(true);
            Object result = singleton.get(null);
            if (result != null) return result;
        }

        Method getter = findMinecraftGetter(mcClass);
        if (getter == null) return null;
        getter.setAccessible(true);
        return getter.invoke(null);
    }

    /**
     * Reads the live user through Minecraft's getter when there is one. External
     * account mods intercept that getter, so reading the raw field would report an
     * account the game is not actually using.
     */
    private static Object readSessionValue() throws Exception {
        if (getSessionMethod != null) {
            Object value = getSessionMethod.invoke(minecraftInstance);
            if (value != null) return value;
        }
        return sessionField.get(minecraftInstance);
    }

    private static String readString(Method accessor, Object session) throws Exception {
        if (session == null || accessor == null) return "";
        Object value = accessor.invoke(session);
        return value == null ? "" : value.toString();
    }

    private static boolean hasLiveSessionProbe() {
        return getConnectionMethod != null || hasSingleplayerServerMethod != null
                || getSingleplayerServerMethod != null || gameModeField != null
                || pendingConnectionField != null;
    }

    private static boolean isInWorld() {
        try {
            if (hasLiveSessionProbe()) {
                // OneClient's PolyPlusLobbyScreen keeps a display ClientLevel/player loaded
                // while sitting at the main menu. Live session objects are the hard guard:
                // a real multiplayer connection, an integrated server, an active game mode,
                // or a connection that is still being established.
                if (getConnectionMethod != null) {
                    Object connection = getConnectionMethod.invoke(minecraftInstance);
                    if (connection != null) return true;
                }
                if (hasSingleplayerServerMethod != null) {
                    Object running = hasSingleplayerServerMethod.invoke(minecraftInstance);
                    if (Boolean.TRUE.equals(running)) return true;
                }
                if (getSingleplayerServerMethod != null) {
                    Object server = getSingleplayerServerMethod.invoke(minecraftInstance);
                    if (server != null) return true;
                }
                if (gameModeField != null && gameModeField.get(minecraftInstance) != null) return true;
                if (pendingConnectionField != null
                        && pendingConnectionField.get(minecraftInstance) != null) return true;
                return false;
            }
            return (playerField != null && playerField.get(minecraftInstance) != null)
                    || (worldField != null && worldField.get(minecraftInstance) != null);
        } catch (Throwable ignored) {
            // Failure to read the guard must fail closed for mutation callers.
            return true;
        }
    }

    private enum Handoff {
        DONE(null), UNAVAILABLE("error:session_thread_unavailable"),
        CANCELLED("error:game_thread_timeout"), RUNNING("error:game_thread_timeout");

        final String error;
        Handoff(String error) { this.error = error; }
    }

    private static Handoff runOnGameThread(Runnable action) {
        if (scheduleMethod == null) return Handoff.UNAVAILABLE;
        final AtomicBoolean claimed = new AtomicBoolean(false);
        final CountDownLatch done = new CountDownLatch(1);
        Runnable wrapped = () -> {
            if (!claimed.compareAndSet(false, true)) return;
            try { action.run(); }
            finally { done.countDown(); }
        };
        boolean scheduled = false;
        try {
            scheduleMethod.invoke(minecraftInstance, wrapped);
            scheduled = true;
            if (done.await(4, TimeUnit.SECONDS)) return Handoff.DONE;
        } catch (InterruptedException interrupted) {
            Thread.currentThread().interrupt();
        } catch (Throwable ignored) {
            // A scheduler can enqueue and then throw. Cancel through the same claim.
        }
        if (claimed.compareAndSet(false, true)) {
            return scheduled ? Handoff.CANCELLED : Handoff.UNAVAILABLE;
        }
        // The callback owns cleanup. Read its result only after the latch publishes it.
        try {
            if (done.await(1, TimeUnit.SECONDS)) return Handoff.DONE;
        } catch (InterruptedException interrupted) {
            Thread.currentThread().interrupt();
        }
        return Handoff.RUNNING;
    }

    private static native void nativeDrain();

    /**
     * Disables queued native drain callbacks before detaching the bridge DLL.
     * Waits for any callback currently inside nativeDrain() to return, so once
     * this returns no in-flight or later callback can enter native code.
     *
     * <p>Lock order: the monitor is only held around the armed check and the
     * nativeDrain call, never across a wait for a worker thread. The native drain
     * handler signals completion and never re-enters this class or waits on the
     * thread calling this method, so blocking here cannot deadlock the handler.</p>
     */
    public static void setNativeDrainArmed(boolean armed) {
        synchronized (nativeDrainLock) {
            nativeDrainArmed = armed;
        }
    }

    /**
     * Hands a native client-thread drain to Minecraft's scheduler without waiting.
     * Returns true once the callback was enqueued; false when the helper is not
     * ready, the client-thread scheduler is unavailable, or scheduling threw.
     */
    public static boolean scheduleNativeDrain() {
        if (!nativeDrainArmed) return false;
        try {
            if (!ready) init();
            if (!ready || scheduleMethod == null || !nativeDrainArmed) return false;
            scheduleMethod.invoke(minecraftInstance, (Runnable) () -> {
                synchronized (nativeDrainLock) {
                    if (nativeDrainArmed) nativeDrain();
                }
            });
            return true;
        } catch (Throwable ignored) {
            return false;
        }
    }

    /**
     * Remembers the launcher account as soon as discovery hints arrive, before an
     * external account mod can switch it. Idempotent and best-effort: a client whose
     * session field is not resolvable yet is retried by init().
     */
    private static void rememberLaunchSession() {
        if (launchSession != null) return;
        try {
            Class<?> mcClass = findMinecraftClass();
            if (mcClass == null) return;
            Object instance = findMinecraftInstance(mcClass);
            if (instance == null) return;
            Field field = findNamedSessionField(mcClass);
            Class<?> sc = null;
            if (field != null) {
                sc = field.getType();
            } else {
                sc = findSessionClass();
                if (sc != null) field = findFieldOfType(mcClass, sc);
            }
            if (field == null) field = discoverSessionField(mcClass, instance);
            if (field == null) return;
            field.setAccessible(true);
            sc = field.getType();
            if (!looksLikeSessionClass(sc)) return;
            Object current = field.get(instance);
            Method getter = findSessionGetter(mcClass, sc);
            if (getter != null) {
                try {
                    Object observed = getter.invoke(instance);
                    if (observed != null && sc.isInstance(observed)) current = observed;
                } catch (Throwable ignored) {}
            }
            if (current != null && sc.isInstance(current)) launchSession = current;
        } catch (Throwable ignored) {}
    }

    private static Method findInstanceMethod(Class<?> owner, String... names) {
        if (owner == null || names == null) return null;
        for (int n = 0; n < names.length; n++) {
            Method method = findNoArgMethod(owner, names[n]);
            if (method != null && !Modifier.isStatic(method.getModifiers())
                    && method.getReturnType() != void.class) {
                try { method.setAccessible(true); } catch (Throwable ignored) {}
                return method;
            }
        }
        return null;
    }

    private static Method findSessionGetter(Class<?> mcClass, Class<?> sc) {
        if (mcClass == null || sc == null) return null;
        String[] names = {"getUser", "getSession", "func_110432_I", "func_71449_j"};
        for (int i = 0; i < names.length; i++) {
            Method method = findNoArgMethod(mcClass, names[i]);
            if (method != null && !Modifier.isStatic(method.getModifiers())
                    && sc.isAssignableFrom(method.getReturnType())) {
                try { method.setAccessible(true); } catch (Throwable ignored) {}
                return method;
            }
        }
        for (Class<?> current = mcClass; current != null && current != Object.class;
             current = current.getSuperclass()) {
            Method[] methods = current.getDeclaredMethods();
            for (int i = 0; i < methods.length; i++) {
                Method method = methods[i];
                if (Modifier.isStatic(method.getModifiers())
                        || method.getParameterTypes().length != 0) continue;
                if (method.getReturnType() != sc) continue;
                try { method.setAccessible(true); } catch (Throwable ignored) {}
                return method;
            }
        }
        return null;
    }

    private static Field findOptionalField(Class<?> owner, String... names) {
        if (owner == null || names == null) return null;
        for (int i = 0; i < names.length; i++) {
            Field field = findField(owner, names[i]);
            if (field != null && !Modifier.isStatic(field.getModifiers())) {
                try { field.setAccessible(true); } catch (Throwable ignored) {}
                return field;
            }
        }
        return null;
    }

    private static Field referenceProbe(Class<?> owner, String... names) {
        for (String name : names) {
            Field field = findOptionalField(owner, name);
            if (field != null && !field.getType().isPrimitive()) return field;
        }
        return null;
    }

    private static void resolveGuardProbes(Class<?> mcClass) {
        getConnectionMethod = findInstanceMethod(mcClass,
                new String[]{"getConnection", "getNetHandler", "func_147114_u"});
        hasSingleplayerServerMethod = findInstanceMethod(mcClass,
                new String[]{"hasSingleplayerServer", "isIntegratedServerRunning"});
        getSingleplayerServerMethod = findInstanceMethod(mcClass,
                new String[]{"getSingleplayerServer", "getIntegratedServer", "func_71401_C"});
        // Legacy playerController survives disconnect and cannot identify a live world.
        gameModeField = referenceProbe(mcClass, "gameMode", "field_1761", "f_91072_");
        pendingConnectionField = referenceProbe(mcClass, "pendingConnection");
    }

    private static void resolveModernStateFields(Class<?> mcClass) {
        servicesField = findOptionalField(mcClass, new String[]{"services"});
        profileFutureField = findOptionalField(mcClass, new String[]{"profileFuture"});
        userApiServiceField = findOptionalField(mcClass, new String[]{"userApiService"});
        userPropertiesFutureField = findOptionalField(mcClass, new String[]{"userPropertiesFuture"});
        playerSocialManagerField = findOptionalField(mcClass, new String[]{"playerSocialManager"});
        remoteFriendListUpdateHandlerField = findOptionalField(mcClass,
                new String[]{"remoteFriendListUpdateHandler"});
        telemetryManagerField = findOptionalField(mcClass, new String[]{"telemetryManager"});
        profileKeyPairManagerField = findOptionalField(mcClass, new String[]{"profileKeyPairManager"});
        reportingContextField = findOptionalField(mcClass, new String[]{"reportingContext"});
        proxyField = findOptionalField(mcClass, new String[]{"proxy"});
        getProxyMethod = findInstanceMethod(mcClass, new String[]{"getProxy"});
        gameDirectoryField = findOptionalField(mcClass, new String[]{"gameDirectory"});
        offlineDeveloperModeField = findOptionalField(mcClass, new String[]{"offlineDeveloperMode"});
        isOfflineDeveloperModeMethod = findInstanceMethod(mcClass,
                new String[]{"isOfflineDeveloperMode"});
    }

    private static void resolveExternalAccountBridge() {
        if (externalSwappedUserResolved) return;
        externalSwappedUserResolved = true;
        try {
            Class<?> ias = tryLoad("ru.vidtu.ias.IASMinecraft");
            if (ias == null) return;
            Field field = ias.getDeclaredField("swappedUser");
            if (!Modifier.isStatic(field.getModifiers())) return;
            if (!field.getType().isAssignableFrom(sessionClass)) return;
            field.setAccessible(true);
            externalSwappedUserField = field;
        } catch (Throwable ignored) {
            externalSwappedUserField = null;
        }
    }

    private static boolean hasModernAccountState() {
        return servicesField != null || profileFutureField != null || userApiServiceField != null
                || userPropertiesFutureField != null || playerSocialManagerField != null
                || remoteFriendListUpdateHandlerField != null || telemetryManagerField != null
                || profileKeyPairManagerField != null || reportingContextField != null;
    }

    private static Object readStaticField(Class<?> owner, String name) {
        if (owner == null) return null;
        try {
            Field field = owner.getDeclaredField(name);
            if (!Modifier.isPublic(field.getModifiers())
                    || !Modifier.isPublic(owner.getModifiers())) {
                field.setAccessible(true);
            }
            return field.get(null);
        } catch (Throwable ignored) {
            try {
                Field field = owner.getField(name);
                return field.get(null);
            } catch (Throwable ignoredAgain) {
                return null;
            }
        }
    }

    private static Class<?> requireClass(ClassLoader loader, String name) throws Exception {
        Class<?> type = loadClass(loader, name);
        if (type == null) throw new IllegalStateException("class unavailable: " + name);
        return type;
    }

    private static Class<?> loadClass(ClassLoader loader, String name) {
        if (name == null || name.isEmpty()) return null;
        try {
            return Class.forName(name, false, loader != null ? loader : SessionSwitcher.class.getClassLoader());
        } catch (Throwable ignored) {}
        try {
            ClassLoader context = Thread.currentThread().getContextClassLoader();
            if (context != null && context != loader) return Class.forName(name, false, context);
        } catch (Throwable ignored) {}
        return null;
    }

    private static boolean matchesType(Class<?> type, Object value) {
        if (value == null) return !type.isPrimitive();
        if (type == boolean.class) return value instanceof Boolean;
        if (type == int.class) return value instanceof Integer;
        if (type == long.class) return value instanceof Long;
        if (type == double.class) return value instanceof Double;
        if (type == float.class) return value instanceof Float;
        return type.isAssignableFrom(value.getClass());
    }

    private static boolean matchesArgs(Class<?>[] types, Object[] args) {
        if (types == null || args == null || types.length != args.length) return false;
        for (int i = 0; i < types.length; i++) {
            if (!matchesType(types[i], args[i])) return false;
        }
        return true;
    }

    private static Object invokeStaticCompatible(Class<?> owner, String name, Object... args)
            throws Exception {
        if (owner == null) throw new IllegalStateException("class unavailable");
        Method[] methods = owner.getDeclaredMethods();
        for (int i = 0; i < methods.length; i++) {
            Method method = methods[i];
            if (!method.getName().equals(name) || !Modifier.isStatic(method.getModifiers())) continue;
            if (!matchesArgs(method.getParameterTypes(), args)) continue;
            method.setAccessible(true);
            return method.invoke(null, args);
        }
        Method[] publicMethods = owner.getMethods();
        for (int i = 0; i < publicMethods.length; i++) {
            Method method = publicMethods[i];
            if (!method.getName().equals(name) || !Modifier.isStatic(method.getModifiers())) continue;
            if (!matchesArgs(method.getParameterTypes(), args)) continue;
            method.setAccessible(true);
            return method.invoke(null, args);
        }
        throw new IllegalStateException("static method unavailable: " + name);
    }

    private static Method findCompatibleMethod(Class<?> owner, String name, Object... args) {
        if (owner == null) return null;
        for (Class<?> current = owner; current != null && current != Object.class;
             current = current.getSuperclass()) {
            Method[] methods = current.getDeclaredMethods();
            for (int i = 0; i < methods.length; i++) {
                Method method = methods[i];
                if (!method.getName().equals(name) || Modifier.isStatic(method.getModifiers())) continue;
                if (!matchesArgs(method.getParameterTypes(), args)) continue;
                try { method.setAccessible(true); } catch (Throwable ignored) {}
                return method;
            }
        }
        Method[] methods = owner.getMethods();
        for (int i = 0; i < methods.length; i++) {
            Method method = methods[i];
            if (!method.getName().equals(name) || Modifier.isStatic(method.getModifiers())) continue;
            if (!matchesArgs(method.getParameterTypes(), args)) continue;
            try { method.setAccessible(true); } catch (Throwable ignored) {}
            return method;
        }
        return null;
    }

    private static Object invokeInstanceCompatible(Object target, String name, Object... args)
            throws Exception {
        if (target == null) throw new IllegalStateException("target unavailable");
        Method method = findCompatibleMethod(target.getClass(), name, args);
        if (method == null) {
            Class<?>[] interfaces = target.getClass().getInterfaces();
            for (int i = 0; i < interfaces.length && method == null; i++) {
                method = findCompatibleMethod(interfaces[i], name, args);
            }
        }
        if (method == null) throw new IllegalStateException("method unavailable: " + name);
        return method.invoke(target, args);
    }

    private static Object newCompatible(Class<?> type, Object... args) throws Exception {
        Constructor<?>[] constructors = type.getDeclaredConstructors();
        for (int i = 0; i < constructors.length; i++) {
            Constructor<?> ctor = constructors[i];
            if (!matchesArgs(ctor.getParameterTypes(), args)) continue;
            ctor.setAccessible(true);
            return ctor.newInstance(args);
        }
        throw new IllegalStateException("constructor unavailable: " + type.getName());
    }

    private static Executor ioExecutor() {
        try {
            Class<?> util = loadClass(SessionSwitcher.class.getClassLoader(), "net.minecraft.util.Util");
            if (util != null) {
                Object executor = invokeStaticCompatible(util, "nonCriticalIoPool");
                if (executor instanceof Executor) return (Executor) executor;
            }
        } catch (Throwable ignored) {}
        return ForkJoinPool.commonPool();
    }

    private static Object readProxy() {
        try {
            if (getProxyMethod != null) {
                Object value = getProxyMethod.invoke(minecraftInstance);
                if (value != null) return value;
            }
            if (proxyField != null) return proxyField.get(minecraftInstance);
        } catch (Throwable ignored) {}
        return java.net.Proxy.NO_PROXY;
    }

    private static java.io.File readGameDirectory() {
        try {
            if (gameDirectoryField != null) {
                Object value = gameDirectoryField.get(minecraftInstance);
                if (value instanceof java.io.File) return (java.io.File) value;
            }
            Method method = findCompatibleMethod(minecraftClass, "gameDirectory");
            if (method != null) {
                Object value = method.invoke(minecraftInstance);
                if (value instanceof java.io.File) return (java.io.File) value;
            }
        } catch (Throwable ignored) {}
        return new java.io.File(".");
    }

    private static boolean readOfflineDeveloperMode() {
        try {
            if (isOfflineDeveloperModeMethod != null) {
                Object value = isOfflineDeveloperModeMethod.invoke(minecraftInstance);
                if (value instanceof Boolean) return ((Boolean) value).booleanValue();
            }
            if (offlineDeveloperModeField != null) {
                Object value = offlineDeveloperModeField.get(minecraftInstance);
                if (value instanceof Boolean) return ((Boolean) value).booleanValue();
            }
        } catch (Throwable ignored) {}
        return false;
    }

    private static CompletableFuture<Object> asyncProfile(final Object services, final UUID uuid,
                                                          Executor executor) {
        return CompletableFuture.supplyAsync(new Supplier<Object>() {
            @Override public Object get() {
                try {
                    Object sessionService = invokeInstanceCompatible(services, "sessionService");
                    return invokeInstanceCompatible(sessionService, "fetchProfile", uuid, Boolean.TRUE);
                } catch (Throwable t) {
                    throw new RuntimeException(t);
                }
            }
        }, executor);
    }

    private static CompletableFuture<Object> asyncUserProperties(final Object apiService,
                                                                final Object offlineProperties,
                                                                Executor executor) {
        return CompletableFuture.supplyAsync(new Supplier<Object>() {
            @Override public Object get() {
                try {
                    Object value = invokeInstanceCompatible(apiService, "fetchProperties");
                    return value != null ? value : offlineProperties;
                } catch (Throwable failure) {
                    Throwable cause = failure;
                    if (cause instanceof java.lang.reflect.InvocationTargetException
                            && ((java.lang.reflect.InvocationTargetException) cause).getCause() != null) {
                        cause = ((java.lang.reflect.InvocationTargetException) cause).getCause();
                    }
                    String name = cause.getClass().getName();
                    if (name.endsWith("AuthenticationException")) return offlineProperties;
                    throw new RuntimeException(cause);
                }
            }
        }, executor);
    }

    private static void addAssignment(List<Field> fields, List<Object> values, Field field, Object value) {
        if (field != null) {
            fields.add(field);
            values.add(value);
        }
    }

    private static ModernState buildModernState(Object replacement, String name,
                                                String uuidText, String token) throws Exception {
        List<Field> fields = new ArrayList<Field>();
        List<Object> values = new ArrayList<Object>();
        ModernState state = new ModernState(fields, values);
        if (!hasModernAccountState()) {
            addAssignment(fields, values, sessionField, replacement);
            state.captureState(fields, values);
            return state;
        }

        ClassLoader loader = SessionSwitcher.class.getClassLoader();
        Object proxy = readProxy();
        java.io.File gameDirectory = readGameDirectory();
        boolean offlineDeveloperMode = readOfflineDeveloperMode();
        boolean offline = offlineDeveloperMode || "0".equals(token);
        UUID uuid = parseUuid(uuidText);
        Executor executor = ioExecutor();

        Class<?> discoveryClass = loadClass(loader,
                "com.mojang.authlib.services.MinecraftServicesDiscoveryService");
        Class<?> yggdrasilClass = discoveryClass != null ? null
                : loadClass(loader, "com.mojang.authlib.yggdrasil.YggdrasilAuthenticationService");
        Object authService;
        if (discoveryClass != null) {
            authService = invokeStaticCompatible(discoveryClass, "create", proxy, Boolean.valueOf(!offline));
        } else if (yggdrasilClass != null) {
            if (offline) {
                try {
                    authService = invokeStaticCompatible(yggdrasilClass, "createOffline", proxy);
                } catch (Throwable offlineFactoryFailed) {
                    authService = newCompatible(yggdrasilClass, proxy);
                }
            } else {
                authService = newCompatible(yggdrasilClass, proxy);
            }
        } else {
            throw new IllegalStateException("authentication service unavailable");
        }
        if (authService == null) throw new IllegalStateException("authentication service unavailable");

        Object services = null;
        if (servicesField != null || profileFutureField != null) {
            Class<?> servicesClass = requireClass(loader, "net.minecraft.server.Services");
            services = invokeStaticCompatible(servicesClass, "create", authService, gameDirectory);
            if (services == null) throw new IllegalStateException("services unavailable");
            if (servicesField != null) addAssignment(fields, values, servicesField, services);
        }

        if (profileFutureField != null) {
            Object profileFuture = offline
                    ? CompletableFuture.completedFuture(null)
                    : asyncProfile(services, uuid, executor);
            addAssignment(fields, values, profileFutureField, profileFuture);
        }

        Object apiService = null;
        if (userApiServiceField != null || userPropertiesFutureField != null
                || playerSocialManagerField != null || telemetryManagerField != null
                || profileKeyPairManagerField != null || reportingContextField != null) {
            if (offline) {
                Class<?> apiClass = requireClass(loader, "com.mojang.authlib.minecraft.UserApiService");
                apiService = readStaticField(apiClass, "OFFLINE");
                if (apiService == null) throw new IllegalStateException("offline user api unavailable");
            } else {
                apiService = invokeInstanceCompatible(authService, "createUserApiService", token);
                if (apiService == null) throw new IllegalStateException("user api unavailable");
            }
            if (userApiServiceField != null) addAssignment(fields, values, userApiServiceField, apiService);
        }

        if (userPropertiesFutureField != null) {
            if (apiService == null) throw new IllegalStateException("user api unavailable");
            Object offlineProperties = null;
            if (offline) {
                Class<?> apiClass = requireClass(loader, "com.mojang.authlib.minecraft.UserApiService");
                offlineProperties = readStaticField(apiClass, "OFFLINE_PROPERTIES");
            }
            if (offline) {
                addAssignment(fields, values, userPropertiesFutureField,
                        CompletableFuture.completedFuture(offlineProperties));
            } else {
                Class<?> apiClass = requireClass(loader, "com.mojang.authlib.minecraft.UserApiService");
                offlineProperties = readStaticField(apiClass, "OFFLINE_PROPERTIES");
                addAssignment(fields, values, userPropertiesFutureField,
                        asyncUserProperties(apiService, offlineProperties, executor));
            }
        }

        Object friendsService = null;
        if (remoteFriendListUpdateHandlerField != null || playerSocialManagerField != null) {
            Method friendsMethod = findCompatibleMethod(authService.getClass(),
                    "createFriendsService", token);
            if (friendsMethod != null) {
                friendsService = friendsMethod.invoke(authService, token);
            }
        }
        Object handler = null;
        if (remoteFriendListUpdateHandlerField != null) {
            if (friendsService == null) throw new IllegalStateException("friends service unavailable");
            Class<?> handlerClass = requireClass(loader,
                    "net.minecraft.client.gui.screens.social.RemoteFriendListUpdateHandler");
            handler = newCompatible(handlerClass, friendsService, minecraftInstance);
            addAssignment(fields, values, remoteFriendListUpdateHandlerField, handler);
            state.remoteFriendListUpdateHandler = handler;
        }
        if (playerSocialManagerField != null) {
            Class<?> socialClass = requireClass(loader,
                    "net.minecraft.client.gui.screens.social.PlayerSocialManager");
            Object social;
            if (handler != null) {
                social = newCompatible(socialClass, minecraftInstance, apiService,
                        friendsService, handler);
            } else {
                social = newCompatible(socialClass, minecraftInstance, apiService);
            }
            addAssignment(fields, values, playerSocialManagerField, social);
            state.playerSocialManager = social;
        }
        if (telemetryManagerField != null) {
            Class<?> telemetryClass = requireClass(loader,
                    "net.minecraft.client.telemetry.ClientTelemetryManager");
            Object telemetry = newCompatible(telemetryClass, minecraftInstance, apiService, replacement);
            addAssignment(fields, values, telemetryManagerField, telemetry);
            state.createdTelemetryManager = telemetry;
        }
        if (profileKeyPairManagerField != null) {
            Class<?> keyClass = requireClass(loader,
                    "net.minecraft.client.multiplayer.ProfileKeyPairManager");
            Object keyManager = invokeStaticCompatible(keyClass, "create", apiService,
                    replacement, gameDirectory.toPath());
            if (keyManager == null) throw new IllegalStateException("profile key manager unavailable");
            addAssignment(fields, values, profileKeyPairManagerField, keyManager);
        }
        if (reportingContextField != null) {
            Class<?> environmentClass = requireClass(loader,
                    "net.minecraft.client.multiplayer.chat.report.ReportEnvironment");
            Object environment = invokeStaticCompatible(environmentClass, "local");
            Class<?> reportingClass = requireClass(loader,
                    "net.minecraft.client.multiplayer.chat.report.ReportingContext");
            Object reporting = invokeStaticCompatible(reportingClass, "create", environment, apiService);
            if (reporting == null) throw new IllegalStateException("reporting context unavailable");
            addAssignment(fields, values, reportingContextField, reporting);
        }

        // The user field is swapped last, after every derived object is ready.
        addAssignment(fields, values, sessionField, replacement);
        state.captureState(fields, values);
        return state;
    }

    private static final class ModernState {
        final List<Field> fieldList;
        final List<Object> valueList;
        Field[] fields;
        Object[] values;
        Object remoteFriendListUpdateHandler;
        Object playerSocialManager;
        Object createdTelemetryManager;

        ModernState(List<Field> fieldList, List<Object> valueList) {
            this.fieldList = fieldList;
            this.valueList = valueList;
        }

        void captureState(List<Field> fields, List<Object> values) {
            this.fields = fields.toArray(new Field[0]);
            this.values = values.toArray(new Object[0]);
        }

        Field[] fieldsFor(Class<?> ignored) {
            return fields;
        }

        Object valueFor(Field field) {
            for (int i = 0; i < fields.length; i++) {
                if (fields[i] == field) return values[i];
            }
            return null;
        }
    }

    private static void invokeNoArgQuietly(Object target, String name) {
        if (target == null) return;
        try {
            Method method = findCompatibleMethod(target.getClass(), name);
            if (method != null && method.getParameterTypes().length == 0) method.invoke(target);
        } catch (Throwable ignored) {}
    }

    private static void disposeModernState(ModernState state) {
        if (state == null) return;
        invokeNoArgQuietly(state.remoteFriendListUpdateHandler, "close");
        invokeNoArgQuietly(state.createdTelemetryManager, "close");
    }

    private static void finishModernState(ModernState state, Object[] previous,
                                          Field[] stateFields) {
        if (state == null) return;
        for (int i = 0; i < stateFields.length; i++) {
            if (stateFields[i] == remoteFriendListUpdateHandlerField) {
                if (previous[i] != null && previous[i] != state.remoteFriendListUpdateHandler) {
                    invokeNoArgQuietly(previous[i], "close");
                }
            }
            if (stateFields[i] == telemetryManagerField) {
                if (previous[i] != null && previous[i] != state.createdTelemetryManager) {
                    invokeNoArgQuietly(previous[i], "close");
                }
            }
        }
        if (state.remoteFriendListUpdateHandler != null && state.playerSocialManager != null) {
            try {
                Method enabled = findCompatibleMethod(state.playerSocialManager.getClass(),
                        "isFriendListEnabled");
                if (enabled != null && Boolean.TRUE.equals(enabled.invoke(state.playerSocialManager))) {
                    invokeNoArgQuietly(state.remoteFriendListUpdateHandler, "start");
                }
            } catch (Throwable ignored) {}
        }
    }

    private static Object createSession(String name, String uuidText, String token) throws Exception {
        UUID uuid = parseUuid(uuidText);
        Constructor<?>[] constructors = sessionClass.getDeclaredConstructors();
        Arrays.sort(constructors, Comparator.comparingInt(SessionSwitcher::constructorScore).reversed());

        for (Constructor<?> ctor : constructors) {
            Class<?>[] types = ctor.getParameterTypes();
            Object[] args = buildConstructorArgs(types, name, uuidText, uuid, token);
            if (args == null) continue;
            try {
                ctor.setAccessible(true);
                return ctor.newInstance(args);
            } catch (Throwable ignored) {
                // Try the next structurally supported shape.
            }
        }
        return null;
    }

    private static int constructorScore(Constructor<?> ctor) {
        Class<?>[] types = ctor.getParameterTypes();
        int score = types.length;
        for (Class<?> type : types) {
            if (type == UUID.class) score += 20;
            else if (type == Optional.class) score += 5;
            else if (type == String.class) score += 3;
            else if (type.isEnum()) score += 2;
            else score -= 100;
        }
        return score;
    }

    private static Object[] buildConstructorArgs(
            Class<?>[] types, String name, String uuidText, UUID uuid, String token) {
        if (types.length < 3 || types.length > 7) return null;
        boolean hasUuid = false;
        int stringCount = 0;
        for (Class<?> type : types) {
            if (type == UUID.class) hasUuid = true;
            if (type == String.class) stringCount++;
        }

        Object[] args = new Object[types.length];
        int stringIndex = 0;
        for (int i = 0; i < types.length; i++) {
            Class<?> type = types[i];
            if (type == String.class) {
                if (stringIndex == 0) args[i] = name;
                else if (!hasUuid && stringIndex == 1) args[i] = uuidText;
                else if (stringCount == 4 && stringIndex == 3) args[i] = "mojang";
                else args[i] = token;
                stringIndex++;
            } else if (type == UUID.class) {
                args[i] = uuid;
            } else if (type == Optional.class) {
                args[i] = Optional.empty();
            } else if (type.isEnum()) {
                args[i] = findAccountEnum(type);
                if (args[i] == null) return null;
            } else {
                return null;
            }
        }
        return args;
    }

    private static Object findAccountEnum(Class<?> type) {
        Object[] values = type.getEnumConstants();
        if (values == null || values.length == 0) return null;
        for (String wanted : new String[]{"MSA", "MICROSOFT", "MOJANG"}) {
            for (Object value : values) {
                if (((Enum<?>) value).name().equalsIgnoreCase(wanted)) return value;
            }
        }
        return values[0];
    }

    private static UUID parseUuid(String value) {
        String clean = value == null ? "" : value.trim();
        if (clean.length() == 32) {
            clean = clean.substring(0, 8) + "-" + clean.substring(8, 12) + "-"
                    + clean.substring(12, 16) + "-" + clean.substring(16, 20)
                    + "-" + clean.substring(20);
        }
        return UUID.fromString(clean);
    }

    private static String readUsername() throws Exception {
        return readString(getUsername, readSessionValue());
    }

    private static String readUuid() throws Exception {
        return readString(getPlayerId, readSessionValue());
    }

    private static Class<?> findMinecraftClass() {
        String[] names = {
                hintedMcClass,
                "net.minecraft.client.Minecraft",
                "net.minecraft.client.MinecraftClient",
                "net.minecraft.class_310",
                "ave"
        };
        for (String name : names) {
            Class<?> result = tryLoad(name);
            if (result != null) return result;
        }
        return null;
    }

    private static Class<?> findSessionClass() {
        String[] names = {
                hintedSessionClass,
                "net.minecraft.client.User",
                "net.minecraft.client.session.Session",
                "net.minecraft.util.Session",
                "net.minecraft.class_320",
                "net.minecraft.unmapped.C_87604186",
                "avm",
                "bhl",
                "bhm"
        };
        for (String name : names) {
            Class<?> result = tryLoad(name);
            if (result != null && looksLikeSessionClass(result)) return result;
        }
        return null;
    }

    private static Class<?> tryLoad(String name) {
        if (name == null || name.isEmpty()) return null;
        try {
            return Class.forName(name, false, SessionSwitcher.class.getClassLoader());
        } catch (Throwable ignored) {}
        try {
            ClassLoader context = Thread.currentThread().getContextClassLoader();
            if (context != null) return Class.forName(name, false, context);
        } catch (Throwable ignored) {}
        return null;
    }

    private static Field findNamedSessionField(Class<?> owner) {
        for (String name : new String[]{"user", "session", "field_71449_j", "f_69329575", "ae", "field_1726", "field_1690"}) {
            Field field = findField(owner, name);
            if (field != null && !Modifier.isStatic(field.getModifiers())
                    && looksLikeSessionClass(field.getType())) {
                return field;
            }
        }
        return null;
    }

    private static Field discoverSessionField(Class<?> owner, Object instance) {
        Field only = null;
        for (Class<?> current = owner; current != null && current != Object.class;
             current = current.getSuperclass()) {
            for (Field field : current.getDeclaredFields()) {
                if (Modifier.isStatic(field.getModifiers()) || !looksLikeSessionClass(field.getType())) continue;
                try {
                    field.setAccessible(true);
                    Object value = field.get(instance);
                    if (value == null || !field.getType().isInstance(value)) continue;
                } catch (Throwable ignored) {
                    continue;
                }
                // Ambiguity is unsafe. Never write to a guessed field.
                if (only != null) return null;
                only = field;
            }
        }
        return only;
    }

    private static boolean looksLikeSessionClass(Class<?> type) {
        if (type == null || type.isPrimitive() || type.isArray()
                || type.getName().startsWith("java.")) return false;

        boolean constructor = false;
        for (Constructor<?> ctor : type.getDeclaredConstructors()) {
            if (constructorScore(ctor) > 0) {
                constructor = true;
                break;
            }
        }
        if (!constructor) return false;

        Method name = findValueMethod(type,
                new String[]{"getUsername", "getName", "func_111285_a", "m_46001946", "method_1676", "c"},
                new String[]{"user", "name"});
        Method token = findValueMethod(type,
                new String[]{"getToken", "getAccessToken", "func_148254_d", "m_50076801", "method_1674", "d"},
                new String[]{"token"});
        return name != null && token != null;
    }

    private static Method findValueMethod(Class<?> type, String[] names, String[] hints) {
        for (String name : names) {
            Method method = findNoArgMethod(type, name);
            if (method != null && isReadableValue(method.getReturnType())) {
                try { method.setAccessible(true); } catch (Throwable ignored) {}
                return method;
            }
        }
        for (Method method : type.getDeclaredMethods()) {
            if (method.getParameterTypes().length != 0 || !isReadableValue(method.getReturnType())) continue;
            String lower = method.getName().toLowerCase();
            for (String hint : hints) {
                if (lower.contains(hint)) {
                    try { method.setAccessible(true); } catch (Throwable ignored) {}
                    return method;
                }
            }
        }
        return null;
    }

    private static boolean isReadableValue(Class<?> type) {
        return type == String.class || type == UUID.class;
    }

    private static Method findNoArgMethod(Class<?> type, String name) {
        for (Class<?> current = type; current != null && current != Object.class;
             current = current.getSuperclass()) {
            try {
                return current.getDeclaredMethod(name);
            } catch (NoSuchMethodException ignored) {}
        }
        return null;
    }

    private static Field findFieldOfType(Class<?> owner, Class<?> type) {
        Field found = null;
        for (Class<?> current = owner; current != null && current != Object.class;
             current = current.getSuperclass()) {
            for (Field field : current.getDeclaredFields()) {
                if (!Modifier.isStatic(field.getModifiers()) && field.getType() == type) {
                    if (found != null) return null;
                    found = field;
                }
            }
        }
        return found;
    }

    private static Field findStaticFieldOfType(Class<?> owner, Class<?> type) {
        for (Class<?> current = owner; current != null && current != Object.class;
             current = current.getSuperclass()) {
            for (Field field : current.getDeclaredFields()) {
                if (Modifier.isStatic(field.getModifiers()) && field.getType() == type) return field;
            }
        }
        return null;
    }

    private static Field findWorldStateField(Class<?> owner, boolean player) {
        String[] names = player
                ? new String[]{"thePlayer", "player", "field_71439_g", "h", "field_1724"}
                : new String[]{"theWorld", "world", "level", "field_71441_e", "f", "field_1687"};
        for (String name : names) {
            Field field = findField(owner, name);
            if (field != null && !Modifier.isStatic(field.getModifiers())) {
                try { field.setAccessible(true); } catch (Throwable ignored) {}
                return field;
            }
        }

        String[] typeHints = player
                ? new String[]{"EntityPlayerSP", "LocalPlayer", "ClientPlayer", "class_746", "bew"}
                : new String[]{"WorldClient", "ClientLevel", "ClientWorld", "class_638", "bdb"};
        for (Class<?> current = owner; current != null && current != Object.class;
             current = current.getSuperclass()) {
            for (Field field : current.getDeclaredFields()) {
                String typeName = field.getType().getName();
                for (String hint : typeHints) {
                    if (typeName.contains(hint)) {
                        try { field.setAccessible(true); } catch (Throwable ignored) {}
                        return field;
                    }
                }
            }
        }
        return null;
    }

    private static Field findField(Class<?> owner, String name) {
        for (Class<?> current = owner; current != null && current != Object.class;
             current = current.getSuperclass()) {
            try {
                return current.getDeclaredField(name);
            } catch (NoSuchFieldException ignored) {}
        }
        return null;
    }

    private static Method findMinecraftGetter(Class<?> mcClass) {
        for (String name : new String[]{"getMinecraft", "getInstance", "func_71410_x", "method_1551", "A"}) {
            Method method = findNoArgMethod(mcClass, name);
            if (method != null && Modifier.isStatic(method.getModifiers())
                    && mcClass.isAssignableFrom(method.getReturnType())) return method;
        }
        for (Method method : mcClass.getDeclaredMethods()) {
            if (Modifier.isStatic(method.getModifiers())
                    && method.getParameterTypes().length == 0
                    && mcClass.isAssignableFrom(method.getReturnType())) return method;
        }
        return null;
    }

    private static Method findScheduleMethod(Class<?> mcClass) {
        for (String name : new String[]{"execute", "addScheduledTask", "func_152344_a", "method_18859", "a"}) {
            for (Class<?> current = mcClass; current != null && current != Object.class;
                 current = current.getSuperclass()) {
                try {
                    Method method = current.getDeclaredMethod(name, Runnable.class);
                    method.setAccessible(true);
                    return method;
                } catch (Throwable ignored) {}
            }
        }
        return null;
    }

    private static boolean connectNow(String host, int port) throws Exception {
        String combined = combinedAddress(host, port);
        Class<?>[] candidates = connectClassCandidates();
        for (int i = 0; i < candidates.length; i++) {
            if (tryModernConnect(candidates[i], host, port, combined)) return true;
        }
        for (int i = 0; i < candidates.length; i++) {
            if (tryLegacyConnect(candidates[i], host, port, combined)) return true;
        }
        return false;
    }

    private static String combinedAddress(String host, int port) {
        boolean ipv6 = host.indexOf(':') >= 0;
        String wrapped = ipv6 ? "[" + host + "]" : host;
        return wrapped + ":" + port;
    }

    private static Class<?>[] connectClassCandidates() {
        List<Class<?>> found = new ArrayList<Class<?>>();
        String[] names = {
                hintedConnectClass,
                "net.minecraft.client.gui.screens.ConnectScreen",
                "net.minecraft.client.gui.screen.ConnectScreen",
                "net.minecraft.class_412",
                "net.minecraft.client.multiplayer.GuiConnecting",
                "net.minecraft.client.gui.GuiConnecting",
                "net.minecraft.unmapped.C_43496149",
                "awz"
        };
        for (int i = 0; i < names.length; i++) {
            Class<?> type = tryLoad(names[i]);
            if (type != null && !found.contains(type)) found.add(type);
        }
        return found.toArray(new Class<?>[0]);
    }

    private static boolean tryModernConnect(Class<?> connectClass, String host, int port, String combined) {
        if (connectClass == null || minecraftClass == null) return false;
        Method[] methods = connectClass.getDeclaredMethods();
        Arrays.sort(methods, Comparator.comparingInt((Method method) -> method.getParameterTypes().length).reversed());

        Object parent = currentScreen();
        for (int m = 0; m < methods.length; m++) {
            Method method = methods[m];
            if (!Modifier.isStatic(method.getModifiers()) || method.getReturnType() != void.class) continue;
            Class<?>[] types = method.getParameterTypes();
            if (types.length < 4 || types.length > 6) continue;
            if (!types[1].isAssignableFrom(minecraftClass)) continue;

            Object[] args = buildConnectArgs(types, parent, host, port, combined);
            if (args == null) continue;
            try {
                method.setAccessible(true);
                method.invoke(null, args);
                return true;
            } catch (Throwable ignored) {
                // Try the next structurally matching connect method.
            }
        }
        return false;
    }

    private static Object[] buildConnectArgs(
            Class<?>[] types, Object parent, String host, int port, String combined) {
        Object[] args = new Object[types.length];
        args[0] = parent != null && types[0].isInstance(parent) ? parent : null;
        args[1] = minecraftInstance;

        int objectIndex = 0;
        for (int i = 2; i < types.length; i++) {
            Class<?> type = types[i];
            if (type == boolean.class || type == Boolean.class) {
                args[i] = Boolean.FALSE;
            } else if (type == int.class || type == Integer.class) {
                args[i] = Integer.valueOf(port);
            } else if (type == String.class) {
                args[i] = objectIndex == 0 ? host : combined;
                objectIndex++;
            } else if (type.isPrimitive()) {
                return null;
            } else {
                Object created = null;
                if (objectIndex == 0) {
                    created = createServerAddress(type, host, port, combined);
                    if (created == null) created = createServerData(type, host, combined);
                } else if (objectIndex == 1) {
                    created = createServerData(type, host, combined);
                    if (created == null) created = createServerAddress(type, host, port, combined);
                }
                if (created == null && i == types.length - 1) {
                    args[i] = null;
                } else if (created == null) {
                    return null;
                } else {
                    args[i] = created;
                    objectIndex++;
                }
            }
        }
        return args;
    }

    private static boolean tryLegacyConnect(Class<?> connectingClass, String host, int port, String combined)
            throws Exception {
        if (connectingClass == null || minecraftClass == null) return false;
        Object parent = currentScreen();
        Object screen = createLegacyConnectingScreen(connectingClass, parent, host, port, combined);
        if (screen == null) return false;
        Method setter = setScreenMethod;
        if (setter == null) setter = findSetScreenMethod(minecraftClass, screenField);
        if (setter == null) setter = findSetScreenFor(minecraftClass, screen.getClass());
        if (setter == null) return false;
        setter.setAccessible(true);
        setter.invoke(minecraftInstance, new Object[]{screen});
        return true;
    }

    private static Object createLegacyConnectingScreen(
            Class<?> connectingClass, Object parent, String host, int port, String combined) {
        Constructor<?>[] constructors = connectingClass.getDeclaredConstructors();
        // Vanilla's own "Join Server" button builds GuiConnecting(GuiScreen, Minecraft,
        // ServerData), and that constructor is the only shape that publishes the entry
        // through Minecraft.setServerData(). The (host, port) shape leaves
        // getCurrentServerData() null for the rest of the session, and the login handler,
        // the resource-pack prompt and the HUDs that show the server name all read it
        // while connecting - a null there is an NPE inside the game, not in this helper.
        // Rank the ServerData-taking shape first so the join is the one vanilla performs.
        Arrays.sort(constructors, Comparator.comparingInt(
                (Constructor<?> ctor) -> legacyConstructorRank(ctor)).reversed());

        for (int i = 0; i < constructors.length; i++) {
            Constructor<?> ctor = constructors[i];
            Class<?>[] types = ctor.getParameterTypes();
            if (types.length < 3 || types.length > 4) continue;
            if (!types[1].isAssignableFrom(minecraftClass)) continue;
            Object[] args = new Object[types.length];
            args[0] = parent != null && types[0].isInstance(parent) ? parent : null;
            args[1] = minecraftInstance;
            Object serverData = null;
            boolean built = true;
            for (int p = 2; p < types.length; p++) {
                Class<?> type = types[p];
                if (type == String.class) args[p] = host;
                else if (type == int.class || type == Integer.class) args[p] = Integer.valueOf(port);
                else if (!type.isPrimitive()) {
                    Object data = createServerData(type, host, combined);
                    if (data == null) {
                        built = false;
                        break;
                    }
                    args[p] = data;
                    serverData = data;
                } else {
                    built = false;
                    break;
                }
            }
            if (!built) continue;
            try {
                ctor.setAccessible(true);
                Object screen = ctor.newInstance(args);
                // The ServerData constructor does this itself; publishing after it returns
                // keeps the narrower (host, port) shape equivalent to vanilla without
                // leaving a half-published entry behind when the constructor throws.
                publishServerData(serverData);
                return screen;
            } catch (Throwable ignored) {
                // Try the next structurally matching constructor.
            }
        }
        return null;
    }

    // Higher rank wins: a ServerData argument outranks a wider signature, so the vanilla
    // shape is picked over an (host, port) overload the client may also declare.
    private static int legacyConstructorRank(Constructor<?> ctor) {
        Class<?>[] types = ctor.getParameterTypes();
        int rank = types.length;
        for (int i = 2; i < types.length; i++) {
            if (acceptsServerData(types[i])) rank += 100;
        }
        return rank;
    }

    // A server entry is constructible from (name, address[, lan]) - the shape
    // createServerData() builds. Structural, so an obfuscated entry class still ranks.
    private static boolean acceptsServerData(Class<?> type) {
        if (type == null || type.isPrimitive() || type == String.class
                || type.getName().startsWith("java.")) return false;
        Constructor<?>[] constructors = type.getDeclaredConstructors();
        for (int i = 0; i < constructors.length; i++) {
            Class<?>[] types = constructors[i].getParameterTypes();
            if (types.length >= 2 && types.length <= 3
                    && types[0] == String.class && types[1] == String.class) return true;
        }
        return false;
    }

    // Mirror of GuiConnecting's own server-entry publication. Silent on clients that
    // expose no setter: the entry is then simply not stored, as before.
    private static void publishServerData(Object data) {
        if (data == null || minecraftInstance == null || minecraftClass == null) return;
        String[] names = {"setServerData", "func_147114_a", "m_23936764", "method_1574", "a"};
        for (int i = 0; i < names.length; i++) {
            Method method = findOneArgMethod(minecraftClass, names[i], data.getClass());
            if (method == null) continue;
            Class<?> param = method.getParameterTypes()[0];
            if (!param.isAssignableFrom(data.getClass())) continue;
            try {
                method.setAccessible(true);
                method.invoke(minecraftInstance, new Object[]{data});
            } catch (Throwable ignored) {}
            return;
        }
    }

    private static Object createServerAddress(Class<?> type, String host, int port, String combined) {
        Object parsed = invokeStaticParser(type, combined);
        if (parsed != null) return parsed;
        parsed = invokeStaticParser(type, host);
        if (parsed != null) return parsed;

        Constructor<?>[] constructors = type.getDeclaredConstructors();
        for (int i = 0; i < constructors.length; i++) {
            Class<?>[] types = constructors[i].getParameterTypes();
            try {
                constructors[i].setAccessible(true);
                if (types.length == 2 && types[0] == String.class
                        && (types[1] == int.class || types[1] == Integer.class)) {
                    return constructors[i].newInstance(new Object[]{host, Integer.valueOf(port)});
                }
                if (types.length == 1 && types[0] == String.class) {
                    Object created = constructors[i].newInstance(new Object[]{combined});
                    if (created != null) return created;
                }
            } catch (Throwable ignored) {}
        }
        return null;
    }

    private static Object invokeStaticParser(Class<?> type, String value) {
        String[] names = {"parseString", "parse", "method_29545", "a"};
        for (int i = 0; i < names.length; i++) {
            try {
                Method method = type.getDeclaredMethod(names[i], String.class);
                if (!Modifier.isStatic(method.getModifiers())) continue;
                if (!type.isAssignableFrom(method.getReturnType()) && method.getReturnType() != type) continue;
                method.setAccessible(true);
                Object parsed = method.invoke(null, new Object[]{value});
                if (parsed != null) return parsed;
            } catch (Throwable ignored) {}
        }
        Method[] methods = type.getDeclaredMethods();
        for (int i = 0; i < methods.length; i++) {
            Method method = methods[i];
            if (!Modifier.isStatic(method.getModifiers()) || method.getParameterTypes().length != 1) continue;
            if (method.getParameterTypes()[0] != String.class) continue;
            if (!type.isAssignableFrom(method.getReturnType()) && method.getReturnType() != type) continue;
            try {
                method.setAccessible(true);
                Object parsed = method.invoke(null, new Object[]{value});
                if (parsed != null) return parsed;
            } catch (Throwable ignored) {}
        }
        return null;
    }

    private static Object createServerData(Class<?> type, String host, String combined) {
        Constructor<?>[] constructors = type.getDeclaredConstructors();
        Arrays.sort(constructors, Comparator.comparingInt((Constructor<?> ctor) -> ctor.getParameterTypes().length));
        String name = host;
        for (int i = 0; i < constructors.length; i++) {
            Class<?>[] types = constructors[i].getParameterTypes();
            if (types.length < 2 || types.length > 3) continue;
            if (types[0] != String.class || types[1] != String.class) continue;
            Object[] args = new Object[types.length];
            args[0] = name;
            args[1] = combined;
            if (types.length == 3) {
                if (types[2] == boolean.class || types[2] == Boolean.class) {
                    args[2] = Boolean.FALSE;
                } else if (types[2].isEnum()) {
                    args[2] = findServerTypeEnum(types[2]);
                    if (args[2] == null) continue;
                } else {
                    continue;
                }
            }
            try {
                constructors[i].setAccessible(true);
                return constructors[i].newInstance(args);
            } catch (Throwable ignored) {}
        }
        if (hintedServerDataClass != null) {
            Class<?> hinted = tryLoad(hintedServerDataClass);
            if (hinted != null && hinted != type) return createServerData(hinted, host, combined);
        }
        return null;
    }

    private static Object findServerTypeEnum(Class<?> type) {
        Object[] values = type.getEnumConstants();
        if (values == null || values.length == 0) return null;
        for (int i = 0; i < values.length; i++) {
            String name = ((Enum<?>) values[i]).name();
            if ("OTHER".equalsIgnoreCase(name) || "NORMAL".equalsIgnoreCase(name)) return values[i];
        }
        return values[values.length - 1];
    }

    private static Object currentScreen() {
        if (screenField == null || minecraftInstance == null) return null;
        try {
            return screenField.get(minecraftInstance);
        } catch (Throwable ignored) {
            return null;
        }
    }

    private static Field findScreenField(Class<?> owner) {
        String[] names = {"currentScreen", "screen", "field_71462_r", "f_70816363", "m", "field_1752"};
        for (int i = 0; i < names.length; i++) {
            Field field = findField(owner, names[i]);
            if (field != null && !Modifier.isStatic(field.getModifiers())
                    && looksLikeScreenClass(field.getType())) {
                try { field.setAccessible(true); } catch (Throwable ignored) {}
                return field;
            }
        }
        Field only = null;
        for (Class<?> current = owner; current != null && current != Object.class;
             current = current.getSuperclass()) {
            Field[] fields = current.getDeclaredFields();
            for (int i = 0; i < fields.length; i++) {
                Field field = fields[i];
                if (Modifier.isStatic(field.getModifiers()) || !looksLikeScreenClass(field.getType())) continue;
                if (only != null) return null;
                only = field;
            }
        }
        if (only != null) {
            try { only.setAccessible(true); } catch (Throwable ignored) {}
        }
        return only;
    }

    private static boolean looksLikeScreenClass(Class<?> type) {
        if (type == null || type.isPrimitive() || type.isArray()
                || type.getName().startsWith("java.")) return false;
        String name = type.getName();
        return name.endsWith("Screen") || name.endsWith("GuiScreen")
                || name.endsWith("class_437") || name.equals("axu")
                || name.equals("net.minecraft.unmapped.C_85740840");
    }

    private static Method findSetScreenMethod(Class<?> mcClass, Field screen) {
        Class<?> screenType = screen == null ? null : screen.getType();
        String[] names = {"setScreen", "displayGuiScreen", "func_147108_a", "m_52715402", "openScreen", "method_1507", "a"};
        for (int i = 0; i < names.length; i++) {
            Method method = findOneArgMethod(mcClass, names[i], screenType);
            if (method != null) return method;
        }
        if (screenType == null) return null;
        return findSetScreenFor(mcClass, screenType);
    }

    private static Method findSetScreenFor(Class<?> mcClass, Class<?> screenType) {
        Method found = null;
        for (Class<?> current = mcClass; current != null && current != Object.class;
             current = current.getSuperclass()) {
            Method[] methods = current.getDeclaredMethods();
            for (int i = 0; i < methods.length; i++) {
                Method method = methods[i];
                if (Modifier.isStatic(method.getModifiers()) || method.getParameterTypes().length != 1) continue;
                if (method.getReturnType() != void.class) continue;
                Class<?> param = method.getParameterTypes()[0];
                if (!param.isAssignableFrom(screenType) && param != screenType) continue;
                if (found != null) return null;
                found = method;
            }
        }
        if (found != null) {
            try { found.setAccessible(true); } catch (Throwable ignored) {}
        }
        return found;
    }

    private static Method findOneArgMethod(Class<?> owner, String name, Class<?> preferredParam) {
        for (Class<?> current = owner; current != null && current != Object.class;
             current = current.getSuperclass()) {
            Method[] methods = current.getDeclaredMethods();
            for (int i = 0; i < methods.length; i++) {
                Method method = methods[i];
                if (!method.getName().equals(name) || method.getParameterTypes().length != 1) continue;
                if (preferredParam != null
                        && !method.getParameterTypes()[0].isAssignableFrom(preferredParam)
                        && method.getParameterTypes()[0] != preferredParam) continue;
                try { method.setAccessible(true); } catch (Throwable ignored) {}
                return method;
            }
        }
        return null;
    }

    private static String describeThrowable(Throwable throwable) {
        StringBuilder result = new StringBuilder();
        Throwable current = throwable;
        for (int depth = 0; current != null && depth < 5; depth++) {
            if (depth > 0) result.append(" caused by ");
            result.append(current.getClass().getSimpleName());
            String message = current.getMessage();
            if (message != null && !message.isEmpty()) result.append(": ").append(message);
            Throwable next = current.getCause();
            if (next == current) break;
            current = next;
        }
        return result.toString();
    }

    private static boolean isBlank(String value) {
        return value == null || value.trim().isEmpty();
    }
}
