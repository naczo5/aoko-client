package com.aoko.helper;

import java.lang.reflect.Constructor;
import java.lang.reflect.Field;
import java.lang.reflect.Method;
import java.util.Optional;
import java.util.UUID;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;

/**
 * Dependency-free structural test for com.aoko.helper.SessionSwitcher.
 *
 * <p>Runs on a plain JVM with no Minecraft on the classpath: the legacy 1.8.9
 * Session, the Forge SRG Session, the 1.21 five-argument Session, the 26.x User
 * shape, the Minecraft owner, the Screen and the ConnectScreen/GuiConnecting
 * classes are all faked here. Covers constructor scoring, argument mapping, UUID
 * normalization, accessor and field discovery, the in-world guard, invalid-input
 * rejection and the fail-closed paths for unknown layouts.</p>
 *
 * <p>Build and run through {@code McInjector/tests/java/run_tests.sh}.</p>
 */
public final class SessionSwitcherStructuralTest {

    // ── Fake session shapes (mirror SessionSwitcherCompatibilityTest) ──────────

    /** 1.8.9 vanilla / Forge SRG shape: four Strings, account type last. */
    public static final class LegacySession {
        final String name;
        final String uuid;
        final String token;
        final String type;

        public LegacySession(String name, String uuid, String token, String type) {
            this.name = name;
            this.uuid = uuid;
            this.token = token;
            this.type = type;
        }

        public String getUsername() { return name; }
        public String getAccessToken() { return token; }
        public String getPlayerID() { return uuid; }
    }

    public static final class ForgeSrgSession {
        final String name;
        final String uuid;
        final String token;
        final String type;

        public ForgeSrgSession(String name, String uuid, String token, String type) {
            this.name = name;
            this.uuid = uuid;
            this.token = token;
            this.type = type;
        }

        public String func_111285_a() { return name; }
        public String func_148254_d() { return token; }
        public String func_148255_b() { return uuid; }
    }

    public static final class Notch189Session {
        final String name;
        final String uuid;
        final String token;
        final String type;

        public Notch189Session(String name, String uuid, String token, String type) {
            this.name = name;
            this.uuid = uuid;
            this.token = token;
            this.type = type;
        }

        public String c() { return name; }
        public String d() { return token; }
        public String b() { return uuid; }
    }

    /** 1.21.x Yarn / Fabric and 26.x User shape. */
    public static final class ModernSession {
        final String name;
        final UUID uuid;
        final String token;
        final Optional<String> xuid;
        final Optional<String> clientId;

        public ModernSession(String name, UUID uuid, String token,
                             Optional<String> xuid, Optional<String> clientId) {
            this.name = name;
            this.uuid = uuid;
            this.token = token;
            this.xuid = xuid;
            this.clientId = clientId;
        }

        public String getName() { return name; }
        public String getAccessToken() { return token; }
        public UUID getUuid() { return uuid; }
    }

    /** Three Strings, no UUID parameter: name, uuid text, token. */
    public static final class LegacyThreeStringSession {
        final String name;
        final String uuid;
        final String token;

        public LegacyThreeStringSession(String name, String uuid, String token) {
            this.name = name;
            this.uuid = uuid;
            this.token = token;
        }

        public String getUsername() { return name; }
        public String getToken() { return token; }
    }

    /** Account-type enum instead of a String type. */
    public enum AccountType { MOJANG, MICROSOFT, MSA }

    public static final class EnumTypeSession {
        final String name;
        final String uuid;
        final String token;
        final AccountType type;

        public EnumTypeSession(String name, String uuid, String token, AccountType type) {
            this.name = name;
            this.uuid = uuid;
            this.token = token;
            this.type = type;
        }

        public String getUsername() { return name; }
        public String getAccessToken() { return token; }
    }

    /** No token-like accessor: must fail structural validation. */
    public static final class SessionWithoutToken {
        final String name;

        public SessionWithoutToken(String name, String uuid, String token, String type) {
            this.name = name;
        }

        public String getUsername() { return name; }
    }

    /** Unsupported constructor parameter: no argument mapping is safe. */
    public static final class UnsupportedSession {
        final Object payload;

        public UnsupportedSession(Object payload) { this.payload = payload; }

        public String getUsername() { return ""; }
        public String getAccessToken() { return ""; }
    }

    // ── Fake Minecraft owners ─────────────────────────────────────────────────

    public static final class MockForgeMinecraft {
        LegacySession field_71449_j;

        static final MockForgeMinecraft INSTANCE = new MockForgeMinecraft();
    }

    public static final class MockNotchMinecraft {
        Notch189Session ae;

        static final MockNotchMinecraft INSTANCE = new MockNotchMinecraft();
    }

    public static final class MockModernMinecraft {
        /** Wrong type under a fast-path name: the name must not win. */
        Object user;
        ModernSession real;

        static final MockModernMinecraft INSTANCE = new MockModernMinecraft();
    }

    public static final class MockAmbiguousMinecraft {
        /** Two live session-typed fields: discovery must refuse to guess. */
        LegacySession first;
        ForgeSrgSession second;

        static final MockAmbiguousMinecraft INSTANCE = new MockAmbiguousMinecraft();
    }

    public static final class MockSingleCandidateMinecraft {
        LegacySession only;

        static final MockSingleCandidateMinecraft INSTANCE = new MockSingleCandidateMinecraft();

        public String name() { return "x"; }
    }

    public static final class MockWorldMinecraft {
        LegacySession session;
        Object thePlayer;
        Object theWorld;

        public LegacySession launch;

        static final MockWorldMinecraft INSTANCE = new MockWorldMinecraft();

        public void setScreen(Object screen) { this.screen = screen; }

        public void schedule(Runnable task) { task.run(); }

        public Object screen;

        public Object carried() { return session; }
    }

    /** 26.x-shaped owner: the main menu can keep a display world/player while the
     *  live connection/server/game-mode probes stay null. */
    public static final class MockMenuMinecraft {
        LegacySession session;
        Object player;
        Object level;
        Object gameMode;
        Object pendingConnection;
        Object connection;
        Object singleplayerServer;
        boolean singleplayerRunning;

        static final MockMenuMinecraft INSTANCE = new MockMenuMinecraft();

        public Object getConnection() { return connection; }
        public boolean hasSingleplayerServer() { return singleplayerRunning || singleplayerServer != null; }
        public Object getSingleplayerServer() { return singleplayerServer; }
        public LegacySession getUser() { return session; }
        public void schedule(Runnable task) { task.run(); }
    }

    /** External account mod shape whose getUser() returns its own cached swappedUser. */
    public static final class MockExternalSwapMinecraft {
        LegacySession session;
        static Object swappedUser;

        static final MockExternalSwapMinecraft INSTANCE = new MockExternalSwapMinecraft();

        public LegacySession getUser() {
            return swappedUser instanceof LegacySession ? (LegacySession) swappedUser : session;
        }

        public void schedule(Runnable task) { task.run(); }
    }

    /** Modern account-scoped fields with no official service classes available. */
    public static final class MockModernFieldsMinecraft {
        LegacySession session;
        Object profileFuture;
        Object userApiService;

        static final MockModernFieldsMinecraft INSTANCE = new MockModernFieldsMinecraft();

        public LegacySession getUser() { return session; }
        public void schedule(Runnable task) { task.run(); }
    }

    /** Fake Screen for the screen-field/`setScreen` discovery paths. */
    public static final class FakeScreen {
        public String getName() { return "FakeScreen"; }
    }

    /** Server entry shape the legacy GuiConnecting constructors take. */
    public static final class FakeServerData {
        final String address;

        public FakeServerData(String name, String address) { this.address = address; }
    }

    /** Minecraft owner that records the entry a legacy connect screen publishes. */
    public static final class MockPublishMinecraft {
        static final MockPublishMinecraft INSTANCE = new MockPublishMinecraft();

        FakeServerData published;

        public void setServerData(FakeServerData data) { this.published = data; }
    }

    /** GuiConnecting stand-in whose ServerData shape throws before it can return. */
    public static final class ThrowingConnecting {
        public ThrowingConnecting(FakeScreen parent, MockPublishMinecraft mc, FakeServerData data) {
            throw new IllegalStateException("constructor failed");
        }
    }

    /** GuiConnecting stand-in whose ServerData shape returns its screen. */
    public static final class WorkingConnecting {
        public WorkingConnecting(FakeScreen parent, MockPublishMinecraft mc, FakeServerData data) {}
    }

    /** Unrelated instance used for the "wrong field owner" fail-closed check. */
    private static final class ForeignOwner {
        @SuppressWarnings("unused")
        LegacySession ae;
    }

    /** Minecraft owner whose scheduler parks the Runnable instead of running it. */
    public static final class MockStallMinecraft {
        Runnable parked;

        public void schedule(Runnable task) { this.parked = task; }
        public void reject(Runnable task) { this.parked = task; throw new IllegalStateException(); }
    }

    /** Scheduler that holds the callback open while the caller stops waiting. */
    public static final class MockRunningMinecraft {
        final CountDownLatch started = new CountDownLatch(1);
        final CountDownLatch finish = new CountDownLatch(1);
        Thread worker;

        public void schedule(Runnable task) throws InterruptedException {
            worker = new Thread(task);
            worker.start();
            started.await();
            // Interrupt the caller's wait after the callback has won the claim.
            Thread.currentThread().interrupt();
        }
    }

    /** Minecraft owner that runs the Runnable on the calling thread and keeps it. */
    public static final class MockInlineMinecraft {
        Runnable last;

        public void schedule(Runnable task) { this.last = task; task.run(); }
    }

    private static int checks;

    private SessionSwitcherStructuralTest() {}

    public static void main(String[] args) throws Exception {
        constructorScoring();
        constructorArgumentMapping();
        uuidNormalization();
        structuralValidation();
        namedFieldDiscovery();
        structuralFieldDiscovery();
        inWorldGuard();
        menuLobbyGuard();
        failClosedMutations();
        invalidAddresses();
        directWriteFallback();
        gameThreadCallbackRunsOnce();
        restoreLaunchSession();
        launchSessionCapturedAtHint();
        externalAccountModCacheSwapped();
        modernStateFailsClosedWithoutOfficialServices();
        legacyConnectPublishesOnlyOnSuccess();
        nativeDrainDisarmGate();
        helpersAndHints();

        System.out.println("SessionSwitcher structural tests passed ("
                + checks + " assertions).");
    }

    // ── Cases ─────────────────────────────────────────────────────────────────

    private static void constructorScoring() throws Exception {
        int legacy = (Integer) invoke("constructorScore", new Class<?>[]{Constructor.class},
                new Object[]{LegacySession.class.getDeclaredConstructors()[0]});
        int modern = (Integer) invoke("constructorScore", new Class<?>[]{Constructor.class},
                new Object[]{ModernSession.class.getDeclaredConstructors()[0]});
        int unsupported = (Integer) invoke("constructorScore", new Class<?>[]{Constructor.class},
                new Object[]{UnsupportedSession.class.getDeclaredConstructors()[0]});
        require(legacy == 4 + 4 * 3, "legacy 4-String score = arity + 3 per String, got " + legacy);
        require(modern == 5 + 3 + 20 + 3 + 5 + 5,
                "modern score = arity + String/UUID/Optional weights, got " + modern);
        require(modern > legacy, "modern 5-arg shape must outrank the legacy shape");
        require(unsupported < 0, "unsupported parameter type must score negative, got " + unsupported);
    }

    private static void constructorArgumentMapping() throws Exception {
        String compact = "12345678123456781234567812345678";

        setStatic("sessionClass", LegacySession.class);
        Object legacy = invoke("createSession", new Class<?>[]{String.class, String.class, String.class},
                new Object[]{"LegacyUser", compact, "legacy-token"});
        require(legacy instanceof LegacySession, "legacy 4-String constructor selected");
        LegacySession ls = (LegacySession) legacy;
        require("LegacyUser".equals(ls.name), "legacy name");
        require(compact.equals(ls.uuid), "legacy uuid stays text");
        require("legacy-token".equals(ls.token), "legacy token");
        require("mojang".equals(ls.type), "legacy 4-String account type is mojang");

        setStatic("sessionClass", ForgeSrgSession.class);
        ForgeSrgSession srg = (ForgeSrgSession) invoke("createSession",
                new Class<?>[]{String.class, String.class, String.class},
                new Object[]{"SrgUser", compact, "srg-token"});
        require("mojang".equals(srg.type), "Forge SRG account type");

        setStatic("sessionClass", Notch189Session.class);
        Notch189Session notch = (Notch189Session) invoke("createSession",
                new Class<?>[]{String.class, String.class, String.class},
                new Object[]{"NotchUser", compact, "notch-token"});
        require("NotchUser".equals(notch.name), "1.8.9 Notch name");
        require(compact.equals(notch.uuid), "1.8.9 Notch uuid text");
        require("notch-token".equals(notch.token), "1.8.9 Notch token");
        require("mojang".equals(notch.type), "1.8.9 Notch account type");

        setStatic("sessionClass", LegacyThreeStringSession.class);
        LegacyThreeStringSession three = (LegacyThreeStringSession) invoke("createSession",
                new Class<?>[]{String.class, String.class, String.class},
                new Object[]{"ThreeUser", compact, "three-token"});
        require("ThreeUser".equals(three.name), "3-String name");
        require(compact.equals(three.uuid), "3-String uuid text slot");
        require("three-token".equals(three.token), "3-String token");

        setStatic("sessionClass", ModernSession.class);
        ModernSession modern = (ModernSession) invoke("createSession",
                new Class<?>[]{String.class, String.class, String.class},
                new Object[]{"ModernUser", compact, "modern-token"});
        require("ModernUser".equals(modern.name), "modern name");
        require("modern-token".equals(modern.token), "modern token");
        require(!modern.xuid.isPresent() && !modern.clientId.isPresent(),
                "modern Optional identifiers are empty");

        setStatic("sessionClass", EnumTypeSession.class);
        EnumTypeSession enumType = (EnumTypeSession) invoke("createSession",
                new Class<?>[]{String.class, String.class, String.class},
                new Object[]{"EnumUser", compact, "enum-token"});
        require(enumType.type == AccountType.MSA, "account enum prefers MSA, got " + enumType.type);
        setStatic("sessionClass", null);
    }

    private static void uuidNormalization() throws Exception {
        UUID parsed = (UUID) invoke("parseUuid", new Class<?>[]{String.class},
                new Object[]{"12345678123456781234567812345678"});
        require("12345678-1234-5678-1234-567812345678".equals(parsed.toString()),
                "compact 32-hex uuid normalized");
        UUID dashed = (UUID) invoke("parseUuid", new Class<?>[]{String.class},
                new Object[]{" 12345678-1234-5678-1234-567812345678 "});
        require(parsed.equals(dashed), "dashed uuid with padding accepted");
        boolean threw = false;
        try {
            invoke("parseUuid", new Class<?>[]{String.class}, new Object[]{"not-a-uuid"});
        } catch (Throwable expected) {
            threw = true;
        }
        require(threw, "invalid uuid text is rejected");
    }

    private static void structuralValidation() throws Exception {
        require((Boolean) invoke("looksLikeSessionClass", new Class<?>[]{Class.class},
                new Object[]{LegacySession.class}), "legacy session validates");
        require((Boolean) invoke("looksLikeSessionClass", new Class<?>[]{Class.class},
                new Object[]{ForgeSrgSession.class}), "Forge SRG session validates");
        require((Boolean) invoke("looksLikeSessionClass", new Class<?>[]{Class.class},
                new Object[]{Notch189Session.class}), "1.8.9 Notch session validates");
        require((Boolean) invoke("looksLikeSessionClass", new Class<?>[]{Class.class},
                new Object[]{ModernSession.class}), "modern session validates");
        require(!(Boolean) invoke("looksLikeSessionClass", new Class<?>[]{Class.class},
                new Object[]{SessionWithoutToken.class}), "session without token accessor rejected");
        require(!(Boolean) invoke("looksLikeSessionClass", new Class<?>[]{Class.class},
                new Object[]{String.class}), "java.* type rejected");
        require(!(Boolean) invoke("looksLikeSessionClass", new Class<?>[]{Class.class},
                new Object[]{int.class}), "primitive rejected");
        require(!(Boolean) invoke("looksLikeSessionClass", new Class<?>[]{Class.class},
                new Object[]{LegacySession[].class}), "array rejected");
    }

    private static void namedFieldDiscovery() throws Exception {
        Field forge = (Field) invoke("findNamedSessionField", new Class<?>[]{Class.class},
                new Object[]{MockForgeMinecraft.class});
        require(forge != null && "field_71449_j".equals(forge.getName()),
                "field_71449_j found on mock Forge Minecraft");

        Field notch = (Field) invoke("findNamedSessionField", new Class<?>[]{Class.class},
                new Object[]{MockNotchMinecraft.class});
        require(notch != null && "ae".equals(notch.getName()),
                "ae found on mock Notch Minecraft");

        Field wrongType = (Field) invoke("findNamedSessionField", new Class<?>[]{Class.class},
                new Object[]{MockModernMinecraft.class});
        require(wrongType == null,
                "name fast path must not accept a field whose type fails validation");
    }

    private static void structuralFieldDiscovery() throws Exception {
        MockSingleCandidateMinecraft single = MockSingleCandidateMinecraft.INSTANCE;
        single.only = new LegacySession("OnlyUser", "12345678123456781234567812345678", "t", "mojang");
        Field found = (Field) invoke("discoverSessionField", new Class<?>[]{Class.class, Object.class},
                new Object[]{MockSingleCandidateMinecraft.class, single});
        require(found != null && "only".equals(found.getName()), "unique live session field discovered");

        Field ambiguous = (Field) invoke("discoverSessionField", new Class<?>[]{Class.class, Object.class},
                new Object[]{MockAmbiguousMinecraft.class, MockAmbiguousMinecraft.INSTANCE});
        require(ambiguous == null, "ambiguous session fields fail closed");

        MockModernMinecraft modern = MockModernMinecraft.INSTANCE;
        modern.real = new ModernSession("ModernOwner", UUID.randomUUID(), "t",
                Optional.<String>empty(), Optional.<String>empty());
        Field typed = (Field) invoke("discoverSessionField", new Class<?>[]{Class.class, Object.class},
                new Object[]{MockModernMinecraft.class, modern});
        require(typed != null && "real".equals(typed.getName()),
                "null-valued structural field skipped while the live one is found");
    }

    private static void inWorldGuard() throws Exception {
        MockWorldMinecraft world = MockWorldMinecraft.INSTANCE;
        world.session = new LegacySession("WorldUser", "12345678123456781234567812345678", "t", "mojang");
        world.launch = world.session;
        setStatic("minecraftInstance", world);
        setStatic("sessionField", MockWorldMinecraft.class.getDeclaredField("session"));
        setStatic("sessionClass", LegacySession.class);
        setStatic("playerField", null);
        setStatic("worldField", null);
        require(!(Boolean) invoke("isInWorld", new Class<?>[0], new Object[0]),
                "no world field set means not in world");

        setStatic("worldField", MockWorldMinecraft.class.getDeclaredField("theWorld"));
        require(!(Boolean) invoke("isInWorld", new Class<?>[0], new Object[0]),
                "null world value means not in world");
        world.theWorld = new Object();
        require((Boolean) invoke("isInWorld", new Class<?>[0], new Object[0]),
                "non-null world value means in world");

        // Wrong field owner: the read throws and the guard must fail closed.
        setStatic("minecraftInstance", new ForeignOwner());
        require((Boolean) invoke("isInWorld", new Class<?>[0], new Object[0]),
                "unreadable player/world fields fail closed as in-world");
        setStatic("worldField", null);
        setStatic("getSessionMethod", null);
    }

    private static void menuLobbyGuard() throws Exception {
        MockMenuMinecraft menu = MockMenuMinecraft.INSTANCE;
        menu.session = new LegacySession("MenuUser", "12345678123456781234567812345678", "t", "mojang");
        menu.player = new Object();
        menu.level = new Object();
        menu.gameMode = null;
        menu.pendingConnection = null;
        menu.connection = null;
        menu.singleplayerServer = null;
        menu.singleplayerRunning = false;
        setStatic("minecraftInstance", menu);
        setStatic("playerField", MockMenuMinecraft.class.getDeclaredField("player"));
        setStatic("worldField", MockMenuMinecraft.class.getDeclaredField("level"));
        setStatic("gameModeField", MockMenuMinecraft.class.getDeclaredField("gameMode"));
        setStatic("pendingConnectionField", MockMenuMinecraft.class.getDeclaredField("pendingConnection"));
        setStatic("getConnectionMethod", MockMenuMinecraft.class.getDeclaredMethod("getConnection"));
        setStatic("hasSingleplayerServerMethod",
                MockMenuMinecraft.class.getDeclaredMethod("hasSingleplayerServer"));
        setStatic("getSingleplayerServerMethod",
                MockMenuMinecraft.class.getDeclaredMethod("getSingleplayerServer"));
        setStatic("getSessionMethod", MockMenuMinecraft.class.getDeclaredMethod("getUser"));

        require(!(Boolean) invoke("isInWorld", new Class<?>[0], new Object[0]),
                "display world/player at a custom main menu are not a live world");
        require(!SessionSwitcher.getSessionInfo().contains("|true|true"),
                "getSessionInfo reports the lobby as not in world");

        menu.connection = new Object();
        require((Boolean) invoke("isInWorld", new Class<?>[0], new Object[0]),
                "live multiplayer connection is a hard in-world guard");
        menu.connection = null;

        menu.singleplayerRunning = true;
        require((Boolean) invoke("isInWorld", new Class<?>[0], new Object[0]),
                "running integrated server is a hard in-world guard");
        menu.singleplayerRunning = false;
        menu.singleplayerServer = new Object();
        require((Boolean) invoke("isInWorld", new Class<?>[0], new Object[0]),
                "integrated server instance is a hard in-world guard");
        menu.singleplayerServer = null;

        menu.gameMode = new Object();
        require((Boolean) invoke("isInWorld", new Class<?>[0], new Object[0]),
                "active game mode is a hard in-world guard");
        menu.gameMode = null;

        menu.pendingConnection = new Object();
        require((Boolean) invoke("isInWorld", new Class<?>[0], new Object[0]),
                "pending connection is a hard in-world guard");
        menu.pendingConnection = null;

        setStatic("gameModeField", null);
        setStatic("pendingConnectionField", null);
        setStatic("getConnectionMethod", null);
        setStatic("hasSingleplayerServerMethod", null);
        setStatic("getSingleplayerServerMethod", null);
        setStatic("playerField", null);
        setStatic("worldField", null);
        setStatic("getSessionMethod", null);
    }

    private static void failClosedMutations() throws Exception {
        // Guard: in world -> refuse before building anything.
        MockWorldMinecraft world = MockWorldMinecraft.INSTANCE;
        world.session = new LegacySession(
                "WorldUser", "12345678123456781234567812345678", "t", "mojang");
        world.launch = world.session;
        world.theWorld = new Object();
        setStatic("ready", Boolean.TRUE);
        setStatic("minecraftInstance", world);
        setStatic("sessionField", MockWorldMinecraft.class.getDeclaredField("session"));
        setStatic("sessionClass", LegacySession.class);
        setStatic("playerField", null);
        setStatic("worldField", MockWorldMinecraft.class.getDeclaredField("theWorld"));
        String inWorld = SessionSwitcher.setSession(
                "Name", "12345678123456781234567812345678", "token");
        require("error:in_world".equals(inWorld), "in-world setSession refused, got " + inWorld);
        String restoreInWorld = SessionSwitcher.restoreSession();
        require("error:in_world".equals(restoreInWorld), "in-world restoreSession refused");
        world.theWorld = null;

        // Blank credentials are rejected before any reflection write.
        String blankName = SessionSwitcher.setSession(
                "  ", "12345678123456781234567812345678", "token");
        require("error:invalid_session_data".equals(blankName), "blank name rejected");
        String blankToken = SessionSwitcher.setSession(
                "Name", "12345678123456781234567812345678", " ");
        require("error:invalid_session_data".equals(blankToken), "blank token rejected");

        // Unsupported constructor shape: refuse instead of guessing.
        setStatic("sessionClass", UnsupportedSession.class);
        setStatic("minecraftInstance", null);
        setStatic("worldField", null);
        String unsupported = SessionSwitcher.setSession(
                "Name", "12345678123456781234567812345678", "token");
        require("error:unsupported_session_constructor".equals(unsupported),
                "unsupported constructor rejected, got " + unsupported);

        // No launch session captured yet: restore must refuse.
        setStatic("launchSession", null);
        String noLaunch = SessionSwitcher.restoreSession();
        require("error:no_launch_session".equals(noLaunch), "missing launch session rejected");

        setStatic("ready", Boolean.FALSE);
        setStatic("sessionClass", null);
    }

    private static void invalidAddresses() throws Exception {
        require("error:invalid_address".equals(SessionSwitcher.joinServer(" ", 25565)),
                "blank host rejected");
        require("error:invalid_address".equals(SessionSwitcher.joinServer("localhost", 0)),
                "port 0 rejected");
        require("error:invalid_address".equals(SessionSwitcher.joinServer("localhost", 65536)),
                "port 65536 rejected");
        StringBuilder longHost = new StringBuilder();
        for (int i = 0; i < 300; i++) longHost.append('a');
        require("error:invalid_address".equals(SessionSwitcher.joinServer(longHost.toString(), 25565)),
                "host longer than 256 characters rejected");

        String noClient = SessionSwitcher.joinServer("localhost", 25565);
        require(noClient.startsWith("error:"), "join without Minecraft fails closed");
        require(!noClient.startsWith("error:invalid_address"),
                "uninitialized client is not reported as a bad address");

        String combined = (String) invoke("combinedAddress", new Class<?>[]{String.class, int.class},
                new Object[]{"2166:0:0:0:0:0:0:1", 25565});
        require("[2166:0:0:0:0:0:0:1]:25565".equals(combined), "IPv6 literal bracketed");
        String plain = (String) invoke("combinedAddress", new Class<?>[]{String.class, int.class},
                new Object[]{"mc.example.com", 25565});
        require("mc.example.com:25565".equals(plain), "host:port combined address");
    }

    private static void directWriteFallback() throws Exception {
        // No scheduler exposed: mutation must fail closed instead of running on
        // the bridge socket thread.
        MockWorldMinecraft world = new MockWorldMinecraft();
        LegacySession original = new LegacySession(
                "Original", "12345678123456781234567812345678", "original-token", "mojang");
        world.session = original;
        world.launch = original;

        setStatic("ready", Boolean.TRUE);
        setStatic("minecraftInstance", world);
        setStatic("sessionField", MockWorldMinecraft.class.getDeclaredField("session"));
        setStatic("sessionClass", LegacySession.class);
        setStatic("scheduleMethod", null);
        setStatic("playerField", null);
        setStatic("worldField", null);
        setStatic("getSessionMethod", null);
        setStatic("externalSwappedUserField", null);
        setStatic("externalSwappedUserResolved", Boolean.TRUE);
        setStatic("launchSession", original);
        setStatic("getUsername", LegacySession.class.getDeclaredMethod("getUsername"));
        setStatic("getPlayerId", LegacySession.class.getDeclaredMethod("getPlayerID"));
        setStatic("getToken", LegacySession.class.getDeclaredMethod("getAccessToken"));
        clearModernStateStatics();

        String refused = SessionSwitcher.setSession(
                "Switched", "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", "switched-token");
        require("error:session_thread_unavailable".equals(refused),
                "no scheduler fails closed with session_thread_unavailable, got " + refused);
        require(world.session == original, "socket thread must not replace the session");

        // With a scheduler, the write is handed off to the client thread.
        setStatic("scheduleMethod", MockWorldMinecraft.class.getDeclaredMethod("schedule", Runnable.class));
        String result = SessionSwitcher.setSession(
                "Switched", "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", "switched-token");
        require("ok:Switched".equals(result), "scheduled write reports the new username, got " + result);
        require(world.session != original, "session field replaced");
        LegacySession written = world.session;
        require("Switched".equals(written.name), "written name");
        require("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa".equals(written.uuid), "written uuid text");
        require("switched-token".equals(written.token), "written token");
        require("mojang".equals(written.type), "written account type");

        String info = SessionSwitcher.getSessionInfo();
        require(info.startsWith("ok|Switched|"), "getSessionInfo reports the swapped session, got " + info);
        require(info.endsWith("|false|true"), "getSessionInfo reports not-in-world and ready, got " + info);
        require((Boolean) invoke("isReady", new Class<?>[0], new Object[0]), "isReady after a swap");
    }

    private static void clearModernStateStatics() throws Exception {
        for (String name : new String[]{"servicesField", "profileFutureField", "userApiServiceField",
                "userPropertiesFutureField", "playerSocialManagerField",
                "remoteFriendListUpdateHandlerField", "telemetryManagerField",
                "profileKeyPairManagerField", "reportingContextField", "proxyField",
                "getProxyMethod", "gameDirectoryField", "offlineDeveloperModeField",
                "isOfflineDeveloperModeMethod", "gameModeField", "pendingConnectionField",
                "getConnectionMethod", "hasSingleplayerServerMethod",
                "getSingleplayerServerMethod"}) {
            setStatic(name, null);
        }
    }

    // One Join press must reach connectNow once. A stalled game thread cancels
    // the queued callback without mutating from the socket thread.
    private static void gameThreadCallbackRunsOnce() throws Exception {
        class Legacy {
            Object playerController = new Object();
            Object field_71442_b = new Object();
            int f_91078_;
            boolean pendingConnection;
        }
        class Modern {
            int gameMode;
            Object f_91072_;
        }
        invoke("resolveGuardProbes", new Class<?>[]{Class.class}, new Object[]{Legacy.class});
        require(getStatic("gameModeField") == null && getStatic("pendingConnectionField") == null,
                "sticky legacy controllers and primitive fields cannot guard disconnects");
        invoke("resolveGuardProbes", new Class<?>[]{Class.class}, new Object[]{Modern.class});
        require(Modern.class.getDeclaredField("f_91072_").equals(getStatic("gameModeField")),
                "modern gameMode resolves past a primitive candidate");
        Class<?>[] signature = {Runnable.class};

        MockStallMinecraft stalled = new MockStallMinecraft();
        setStatic("minecraftInstance", stalled);
        setStatic("scheduleMethod", MockStallMinecraft.class.getDeclaredMethod("schedule", Runnable.class));
        setStatic("playerField", null);
        setStatic("worldField", null);
        setStatic("getConnectionMethod", null);
        setStatic("hasSingleplayerServerMethod", null);
        setStatic("getSingleplayerServerMethod", null);
        setStatic("gameModeField", null);
        setStatic("pendingConnectionField", null);

        int[] stalledRuns = {0};
        Object ran = invoke("runOnGameThread", signature,
                new Object[]{(Runnable) () -> stalledRuns[0]++});
        require("CANCELLED".equals(ran.toString()), "a timed-out handoff reports failure");
        require(stalledRuns[0] == 0, "the socket thread never mutates directly, got " + stalledRuns[0]);
        require(stalled.parked != null, "the scheduler received the callback");

        // The game thread resumes and delivers the callback it accepted earlier.
        stalled.parked.run();
        require(stalledRuns[0] == 0,
                "a callback resuming after timeout must not repeat the cancelled mutation, got "
                        + stalledRuns[0]);

        setStatic("scheduleMethod", MockStallMinecraft.class.getDeclaredMethod("reject", Runnable.class));
        Object rejected = invoke("runOnGameThread", signature,
                new Object[]{(Runnable) () -> stalledRuns[0]++});
        stalled.parked.run();
        require("UNAVAILABLE".equals(rejected.toString()) && stalledRuns[0] == 0,
                "a throwing scheduler cancels even a queued callback");

        // No scheduler: no action from the calling thread.
        setStatic("scheduleMethod", null);
        int[] noSchedulerRuns = {0};
        Object noScheduler = invoke("runOnGameThread", signature,
                new Object[]{(Runnable) () -> noSchedulerRuns[0]++});
        require("UNAVAILABLE".equals(noScheduler.toString()) && noSchedulerRuns[0] == 0,
                "missing scheduler fails closed without direct mutation");

        MockRunningMinecraft running = new MockRunningMinecraft();
        setStatic("minecraftInstance", running);
        setStatic("scheduleMethod", MockRunningMinecraft.class.getDeclaredMethod("schedule", Runnable.class));
        try {
            Object claimed = invoke("runOnGameThread", signature, new Object[]{(Runnable) () -> {
                running.started.countDown();
                try { running.finish.await(); }
                catch (InterruptedException e) { Thread.currentThread().interrupt(); }
            }});
            require("RUNNING".equals(claimed.toString()), "the callback retains ownership after a lost wait");
        } finally {
            Thread.interrupted();
            running.finish.countDown();
            if (running.worker != null) running.worker.join();
        }

        // Order reversed: the game thread wins the claim, and a scheduler that
        // delivers the same callback twice must still mutate once.
        MockInlineMinecraft inline = new MockInlineMinecraft();
        setStatic("minecraftInstance", inline);
        setStatic("scheduleMethod", MockInlineMinecraft.class.getDeclaredMethod("schedule", Runnable.class));

        int[] inlineRuns = {0};
        Object inlineRan = invoke("runOnGameThread", signature,
                new Object[]{(Runnable) () -> inlineRuns[0]++});
        require("DONE".equals(inlineRan.toString()), "game-thread execution reports success");
        require(inlineRuns[0] == 1, "the game thread mutates once, got " + inlineRuns[0]);
        inline.last.run();
        require(inlineRuns[0] == 1,
                "a callback re-delivered by the scheduler must not repeat the mutation, got "
                        + inlineRuns[0]);

        setStatic("scheduleMethod", null);
    }

    private static void restoreLaunchSession() throws Exception {
        MockWorldMinecraft world = MockWorldMinecraft.INSTANCE;
        LegacySession launch = new LegacySession(
                "LaunchUser", "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb", "launch-token", "mojang");
        world.session = new LegacySession(
                "Other", "cccccccccccccccccccccccccccccccc", "other-token", "mojang");
        world.launch = launch;

        setStatic("ready", Boolean.TRUE);
        setStatic("minecraftInstance", world);
        setStatic("sessionField", MockWorldMinecraft.class.getDeclaredField("session"));
        setStatic("sessionClass", LegacySession.class);
        setStatic("scheduleMethod",
                MockWorldMinecraft.class.getDeclaredMethod("schedule", Runnable.class));
        setStatic("playerField", null);
        setStatic("worldField", null);
        setStatic("getSessionMethod", null);
        setStatic("externalSwappedUserField", null);
        setStatic("externalSwappedUserResolved", Boolean.TRUE);
        setStatic("launchSession", launch);
        setStatic("getUsername", LegacySession.class.getDeclaredMethod("getUsername"));
        setStatic("getPlayerId", LegacySession.class.getDeclaredMethod("getPlayerID"));
        setStatic("getToken", LegacySession.class.getDeclaredMethod("getAccessToken"));
        clearModernStateStatics();

        String restored = SessionSwitcher.restoreSession();
        require("ok:LaunchUser".equals(restored), "restore reports the launch username, got " + restored);
        require(world.session == launch, "restore reinstates the captured launch session");
        setStatic("launchSession", null);
        setStatic("sessionField", null);
    }

    private static void launchSessionCapturedAtHint() throws Exception {
        MockWorldMinecraft world = MockWorldMinecraft.INSTANCE;
        LegacySession launch = new LegacySession(
                "Launcher", "dddddddddddddddddddddddddddddddd", "launch-token", "mojang");
        LegacySession external = new LegacySession(
                "External", "eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee", "external-token", "mojang");
        world.session = launch;
        world.launch = launch;
        SessionSwitcher.hint(MockWorldMinecraft.class.getName(), LegacySession.class.getName());
        Object captured = getStatic("launchSession");
        require(captured == launch, "hint captures the launch session before external mods switch");

        world.session = external;
        setStatic("ready", Boolean.TRUE);
        setStatic("minecraftInstance", world);
        setStatic("sessionField", MockWorldMinecraft.class.getDeclaredField("session"));
        setStatic("sessionClass", LegacySession.class);
        setStatic("scheduleMethod",
                MockWorldMinecraft.class.getDeclaredMethod("schedule", Runnable.class));
        setStatic("playerField", null);
        setStatic("worldField", null);
        setStatic("getSessionMethod", null);
        setStatic("externalSwappedUserField", null);
        setStatic("externalSwappedUserResolved", Boolean.TRUE);
        setStatic("getUsername", LegacySession.class.getDeclaredMethod("getUsername"));
        setStatic("getPlayerId", LegacySession.class.getDeclaredMethod("getPlayerID"));
        setStatic("getToken", LegacySession.class.getDeclaredMethod("getAccessToken"));
        clearModernStateStatics();

        String restored = SessionSwitcher.restoreSession();
        require("ok:Launcher".equals(restored),
                "restore returns the session captured at hint, got " + restored);
        require(world.session == launch, "restore reinstates the hint-captured launch session");
        setStatic("launchSession", null);
        setStatic("sessionField", null);
    }

    private static void externalAccountModCacheSwapped() throws Exception {
        MockExternalSwapMinecraft world = MockExternalSwapMinecraft.INSTANCE;
        LegacySession launch = new LegacySession(
                "Launcher", "11111111111111111111111111111111", "launch-token", "mojang");
        LegacySession external = new LegacySession(
                "External", "22222222222222222222222222222222", "external-token", "mojang");
        world.session = external;
        MockExternalSwapMinecraft.swappedUser = external;

        setStatic("ready", Boolean.TRUE);
        setStatic("minecraftInstance", world);
        setStatic("sessionField", MockExternalSwapMinecraft.class.getDeclaredField("session"));
        setStatic("sessionClass", LegacySession.class);
        setStatic("scheduleMethod",
                MockExternalSwapMinecraft.class.getDeclaredMethod("schedule", Runnable.class));
        setStatic("playerField", null);
        setStatic("worldField", null);
        setStatic("getSessionMethod",
                MockExternalSwapMinecraft.class.getDeclaredMethod("getUser"));
        setStatic("externalSwappedUserField",
                MockExternalSwapMinecraft.class.getDeclaredField("swappedUser"));
        setStatic("externalSwappedUserResolved", Boolean.TRUE);
        setStatic("launchSession", launch);
        setStatic("getUsername", LegacySession.class.getDeclaredMethod("getUsername"));
        setStatic("getPlayerId", LegacySession.class.getDeclaredMethod("getPlayerID"));
        setStatic("getToken", LegacySession.class.getDeclaredMethod("getAccessToken"));
        clearModernStateStatics();

        String switched = SessionSwitcher.setSession(
                "Switched", "33333333333333333333333333333333", "switched-token");
        require("ok:Switched".equals(switched),
                "switch through an external getter override succeeds, got " + switched);
        require(world.session != external && world.session == MockExternalSwapMinecraft.swappedUser,
                "external account mod cache is updated with the new user");
        require(SessionSwitcher.getSessionInfo().startsWith("ok|Switched|"),
                "getSessionInfo reads the active getter");

        String restored = SessionSwitcher.restoreSession();
        require("ok:Launcher".equals(restored),
                "restore through the external getter succeeds, got " + restored);
        require(world.session == launch && MockExternalSwapMinecraft.swappedUser == launch,
                "restore updates both the vanilla field and the external cache");
        MockExternalSwapMinecraft.swappedUser = null;
        setStatic("externalSwappedUserField", null);
        setStatic("getSessionMethod", null);
        setStatic("sessionField", null);
        setStatic("launchSession", null);
    }

    private static void modernStateFailsClosedWithoutOfficialServices() throws Exception {
        MockModernFieldsMinecraft world = MockModernFieldsMinecraft.INSTANCE;
        LegacySession original = new LegacySession(
                "ModernUser", "44444444444444444444444444444444", "modern-token", "mojang");
        Object oldProfile = new Object();
        Object oldApi = new Object();
        world.session = original;
        world.profileFuture = oldProfile;
        world.userApiService = oldApi;

        setStatic("ready", Boolean.TRUE);
        setStatic("minecraftInstance", world);
        setStatic("sessionField", MockModernFieldsMinecraft.class.getDeclaredField("session"));
        setStatic("sessionClass", LegacySession.class);
        setStatic("scheduleMethod",
                MockModernFieldsMinecraft.class.getDeclaredMethod("schedule", Runnable.class));
        setStatic("playerField", null);
        setStatic("worldField", null);
        setStatic("getSessionMethod",
                MockModernFieldsMinecraft.class.getDeclaredMethod("getUser"));
        setStatic("externalSwappedUserField", null);
        setStatic("externalSwappedUserResolved", Boolean.TRUE);
        setStatic("launchSession", original);
        setStatic("getUsername", LegacySession.class.getDeclaredMethod("getUsername"));
        setStatic("getPlayerId", LegacySession.class.getDeclaredMethod("getPlayerID"));
        setStatic("getToken", LegacySession.class.getDeclaredMethod("getAccessToken"));
        clearModernStateStatics();
        setStatic("profileFutureField",
                MockModernFieldsMinecraft.class.getDeclaredField("profileFuture"));
        setStatic("userApiServiceField",
                MockModernFieldsMinecraft.class.getDeclaredField("userApiService"));

        String outcome = SessionSwitcher.setSession(
                "Other", "55555555555555555555555555555555", "other-token");
        require("error:session_state_failed".equals(outcome),
                "modern swap fails closed when official services cannot be built, got " + outcome);
        require(world.session == original, "failed modern build leaves the user untouched");
        require(world.profileFuture == oldProfile && world.userApiService == oldApi,
                "failed modern build leaves derived state untouched");

        clearModernStateStatics();
        setStatic("getSessionMethod", null);
        setStatic("sessionField", null);
        setStatic("launchSession", null);
    }

    // The ServerData shape builds the entry the client reads back through
    // getCurrentServerData(); publishing it before the constructor returns would leave
    // the game holding an entry for a screen that was never created.
    private static void legacyConnectPublishesOnlyOnSuccess() throws Exception {
        MockPublishMinecraft mc = MockPublishMinecraft.INSTANCE;
        mc.published = null;
        setStatic("minecraftInstance", mc);
        setStatic("minecraftClass", MockPublishMinecraft.class);
        setStatic("screenField", null);

        Class<?>[] signature = {Class.class, Object.class, String.class, int.class, String.class};
        String[] address = {"example.org", "25565", "example.org:25565"};

        Object failed = invoke("createLegacyConnectingScreen", signature,
                new Object[]{ThrowingConnecting.class, new FakeScreen(),
                        address[0], Integer.valueOf(address[1]), address[2]});
        require(failed == null, "a throwing constructor yields no screen, got " + failed);
        require(mc.published == null, "a failed constructor must not publish a server entry");

        Object screen = invoke("createLegacyConnectingScreen", signature,
                new Object[]{WorkingConnecting.class, new FakeScreen(),
                        address[0], Integer.valueOf(address[1]), address[2]});
        require(screen instanceof WorkingConnecting, "the working constructor returns its screen");
        require(mc.published != null, "the working constructor publishes the server entry");
        require(address[2].equals(mc.published.address),
                "published address is host:port, got " + mc.published.address);
    }

    // Disarm must both refuse queued callbacks and wait for a callback already
    // inside nativeDrain before returning (Unload deletes the class ref and the
    // bridge DLL after this call).
    private static void nativeDrainDisarmGate() throws Exception {
        MockStallMinecraft mc = new MockStallMinecraft();
        setStatic("ready", Boolean.TRUE);
        setStatic("minecraftInstance", mc);
        setStatic("scheduleMethod", MockStallMinecraft.class.getDeclaredMethod("schedule", Runnable.class));
        SessionSwitcher.setNativeDrainArmed(true);
        final CountDownLatch release = new CountDownLatch(1);
        try {
            require(SessionSwitcher.scheduleNativeDrain(), "armed helper enqueues a drain");
            require(mc.parked != null, "drain callback was handed to the scheduler");
            SessionSwitcher.setNativeDrainArmed(false);
            mc.parked.run();
            require(!SessionSwitcher.scheduleNativeDrain(), "disarmed helper refuses to schedule");

            SessionSwitcher.setNativeDrainArmed(true);
            mc.parked = null;
            require(SessionSwitcher.scheduleNativeDrain(), "re-armed helper enqueues a drain");
            boolean calledNative = false;
            try {
                mc.parked.run();
            } catch (UnsatisfiedLinkError expected) {
                calledNative = true;
            }
            require(calledNative,
                    "armed callback still reaches nativeDrain without a native library bound");

            final Object lock = getStatic("nativeDrainLock");
            require(lock != null, "nativeDrainLock exists");
            final CountDownLatch held = new CountDownLatch(1);
            Thread holder = new Thread(() -> {
                synchronized (lock) {
                    held.countDown();
                    try { release.await(); }
                    catch (InterruptedException ignored) { Thread.currentThread().interrupt(); }
                }
            });
            holder.setDaemon(true);
            holder.start();
            require(held.await(5, TimeUnit.SECONDS), "callback monitor is held");

            final AtomicBoolean returned = new AtomicBoolean(false);
            Thread disarmer = new Thread(() -> {
                SessionSwitcher.setNativeDrainArmed(false);
                returned.set(true);
            });
            disarmer.setDaemon(true);
            disarmer.start();
            boolean blocked = false;
            long deadline = System.nanoTime() + TimeUnit.SECONDS.toNanos(5);
            while (System.nanoTime() < deadline) {
                if (disarmer.getState() == Thread.State.BLOCKED) {
                    blocked = true;
                    break;
                }
                Thread.sleep(1);
            }
            require(blocked && !returned.get(),
                    "disarm waits for an in-flight drain callback to finish");
            release.countDown();
            disarmer.join(5000);
            require(returned.get() && !disarmer.isAlive(),
                    "disarm returns once the in-flight drain callback has exited");
            holder.join(5000);
        } finally {
            release.countDown();
            SessionSwitcher.setNativeDrainArmed(true);
            setStatic("scheduleMethod", null);
            setStatic("ready", Boolean.FALSE);
        }
    }

    private static void helpersAndHints() throws Exception {
        String described = (String) invoke("describeThrowable", new Class<?>[]{Throwable.class},
                new Object[]{new java.util.concurrent.CompletionException(
                        new IllegalStateException("boom"))});
        require(described.contains("CompletionException"), "describeThrowable names the outer type");
        require(described.contains("caused by IllegalStateException: boom"),
                "describeThrowable walks the cause chain, got " + described);

        require((Boolean) invoke("isBlank", new Class<?>[]{String.class}, new Object[]{null}),
                "null is blank");
        require((Boolean) invoke("isBlank", new Class<?>[]{String.class}, new Object[]{" \t"}),
                "whitespace is blank");
        require(!(Boolean) invoke("isBlank", new Class<?>[]{String.class}, new Object[]{"x"}),
                "text is not blank");

        SessionSwitcher.hint("net.minecraft.client.Minecraft", "net.minecraft.util.Session");
        SessionSwitcher.hintConnect("net.minecraft.client.gui.GuiConnecting",
                "net.minecraft.client.multiplayer.ServerAddress", "net.minecraft.client.multiplayer.ServerData");
        require(!SessionSwitcher.isReady(), "no Minecraft on the classpath means not ready");

        setStatic("ready", Boolean.FALSE);
        setStatic("sessionClass", null);
    }

    // ── Reflection plumbing ───────────────────────────────────────────────────

    private static void setStatic(String name, Object value) throws Exception {
        Field field = SessionSwitcher.class.getDeclaredField(name);
        field.setAccessible(true);
        if (value instanceof Boolean && field.getType() == boolean.class) {
            field.setBoolean(null, (Boolean) value);
            return;
        }
        field.set(null, value);
    }

    private static Object getStatic(String name) throws Exception {
        Field field = SessionSwitcher.class.getDeclaredField(name);
        field.setAccessible(true);
        return field.get(null);
    }

    private static Object invoke(String name, Class<?>[] parameterTypes, Object[] args) throws Exception {
        Method method = SessionSwitcher.class.getDeclaredMethod(name, parameterTypes);
        method.setAccessible(true);
        try {
            return method.invoke(null, args);
        } catch (java.lang.reflect.InvocationTargetException e) {
            Throwable cause = e.getCause();
            if (cause instanceof Exception) throw (Exception) cause;
            throw e;
        }
    }

    private static void require(boolean condition, String label) {
        checks++;
        if (!condition) throw new AssertionError("FAILED: " + label);
    }
}
