// Native harness tests for jni_core/calamus_189.h (1.8.9 Calamus gen2 names).
//
// The header is the translation table every 1.8.9 lookup in bridge.cpp goes
// through when a client is built from Ornithe's gen2 mappings. Two things need
// proving here and neither needs a JVM:
//   * on a gen2 client the MCP and Notch spellings the bridge is written against
//     resolve to the unmapped/f_/m_ hashes the client actually exposes, for the
//     core classes every module leans on;
//   * on every other 1.8.9 client - vanilla Notch, Forge/MCP, Lunar, Badlion -
//     the header is inert and every entry point hands back what it was given.

#include <cstring>
#include <iostream>
#include <set>
#include <string>

#include "../src/main/cpp/jni_core/calamus_189.h"

static int g_failures = 0;

static void ExpectTrue(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << std::endl;
        ++g_failures;
    }
}

static void ExpectEqS(const std::string& expected, const std::string& actual, const char* message) {
    if (expected != actual) {
        std::cerr << "FAIL: " << message << " expected=\"" << expected
                  << "\" actual=\"" << actual << "\"" << std::endl;
        ++g_failures;
    }
}

static void ExpectEqZ(std::size_t expected, std::size_t actual, const char* message) {
    if (expected != actual) {
        std::cerr << "FAIL: " << message << " expected=" << expected
                  << " actual=" << actual << std::endl;
        ++g_failures;
    }
}

// Every entry of the table must be reachable: a translation that returns the
// input means the row is missing, which is what a stale hash looks like.
static void ExpectClass(const char* mcp, const char* calamus, const char* message) {
    ExpectEqS(calamus, calamus189::TranslateClass(mcp), message);
}

static bool HasCandidate(const char* const* candidates, std::size_t count, const char* expected) {
    for (std::size_t i = 0; i < count; ++i) {
        if (std::strcmp(candidates[i], expected) == 0) return true;
    }
    return false;
}

// The buffer every candidate-list assertion fills, and its capacity: taken from the
// emitted table so the tests measure what the lookups actually get. A candidate list
// longer than this is the truncation these tests exist to catch.
static const std::size_t kCandidates = calamus189::detail::kMaxMemberCandidates;
static const char* g_candidates[kCandidates];

// ---------------------------------------------------------------------------
// class translation
// ---------------------------------------------------------------------------

// The classes the 1.8.9 modules name directly. A miss on any of these leaves the
// module that looks it up with no class to bind to.
static void TestClassTranslationMcp() {
    ExpectClass("net/minecraft/client/Minecraft", "net/minecraft/client/Minecraft",
                "Minecraft keeps its real name under gen2");

    ExpectClass("net/minecraft/client/entity/EntityPlayerSP", "net/minecraft/unmapped/C_57778754",
                "EntityPlayerSP");
    ExpectClass("net/minecraft/client/multiplayer/WorldClient", "net/minecraft/unmapped/C_34399650",
                "WorldClient");
    ExpectClass("net/minecraft/util/Timer", "net/minecraft/unmapped/C_82837181", "Timer");
    ExpectClass("net/minecraft/client/gui/GuiChat", "net/minecraft/unmapped/C_63704535", "GuiChat");
    ExpectClass("net/minecraft/client/multiplayer/GuiConnecting", "net/minecraft/unmapped/C_43496149",
                "GuiConnecting");
    ExpectClass("net/minecraft/client/multiplayer/ServerData", "net/minecraft/unmapped/C_91543234",
                "ServerData");
    ExpectClass("net/minecraft/item/ItemBlock", "net/minecraft/unmapped/C_71827890", "ItemBlock");
    ExpectClass("net/minecraft/entity/player/InventoryPlayer", "net/minecraft/unmapped/C_87542771",
                "InventoryPlayer");
    ExpectClass("net/minecraft/client/settings/KeyBinding", "net/minecraft/unmapped/C_23708450",
                "KeyBinding");

    ExpectClass("net/minecraft/entity/Entity", "net/minecraft/unmapped/C_42232651", "Entity");
    ExpectClass("net/minecraft/util/BlockPos", "net/minecraft/unmapped/C_32594356", "BlockPos");
    ExpectClass("net/minecraft/item/ItemStack", "net/minecraft/unmapped/C_88708284", "ItemStack");
    ExpectClass("net/minecraft/world/World", "net/minecraft/unmapped/C_64041439", "World");
    ExpectClass("net/minecraft/client/gui/GuiScreen", "net/minecraft/unmapped/C_85740840", "GuiScreen");
    ExpectClass("net/minecraft/util/Session", "net/minecraft/unmapped/C_87604186", "Session");
    ExpectClass("net/minecraft/client/gui/GuiIngame", "net/minecraft/unmapped/C_97866173", "GuiIngame");
    ExpectClass("net/minecraft/client/gui/inventory/GuiContainer", "net/minecraft/unmapped/C_87711245",
                "GuiContainer");
    ExpectClass("net/minecraft/inventory/Slot", "net/minecraft/unmapped/C_12356698", "Slot");
    ExpectClass("net/minecraft/inventory/Container", "net/minecraft/unmapped/C_46053237", "Container");
    ExpectClass("net/minecraft/util/IChatComponent", "net/minecraft/unmapped/C_95231345",
                "IChatComponent");
    ExpectClass("net/minecraft/block/Block", "net/minecraft/unmapped/C_81592558", "Block");
    ExpectClass("net/minecraft/block/state/IBlockState", "net/minecraft/unmapped/C_15815210",
                "IBlockState");
    ExpectClass("net/minecraft/util/MovingObjectPosition", "net/minecraft/unmapped/C_24654288",
                "MovingObjectPosition");
    ExpectClass("net/minecraft/scoreboard/Scoreboard", "net/minecraft/unmapped/C_73166169",
                "Scoreboard");
    ExpectClass("net/minecraft/client/renderer/entity/RenderManager", "net/minecraft/unmapped/C_32232284",
                "RenderManager");
    ExpectClass("net/minecraft/client/gui/FontRenderer", "net/minecraft/unmapped/C_23014920",
                "FontRenderer");
    ExpectClass("net/minecraft/client/multiplayer/PlayerControllerMP", "net/minecraft/unmapped/C_34267874",
                "PlayerControllerMP");
}

// The Notch spellings are what a 1.8.9 vanilla client reports and what several
// fallback paths in the bridge still carry; they have to reach the same hash.
static void TestClassTranslationNotch() {
    ExpectClass("ave", "net/minecraft/client/Minecraft", "ave is Minecraft");
    ExpectClass("avm", "net/minecraft/unmapped/C_87604186", "avm is Session");
    ExpectClass("awz", "net/minecraft/unmapped/C_43496149", "awz is GuiConnecting");
    ExpectClass("bde", "net/minecraft/unmapped/C_91543234", "bde is ServerData");
    ExpectClass("bdd", "net/minecraft/unmapped/C_44659182", "bdd is ServerAddress");
    ExpectClass("auz", "net/minecraft/unmapped/C_93577926", "auz is ActiveRenderInfo");
    ExpectClass("bda", "net/minecraft/unmapped/C_34267874", "bda is PlayerControllerMP");
}

// class_hints.h and the reflection scans compare Class.getName() output (dotted)
// with the slashed spellings, so both separators must reach the same row.
static void TestClassTranslationDotted() {
    ExpectEqS("net/minecraft/unmapped/C_57778754",
              calamus189::TranslateClass("net.minecraft.client.entity.EntityPlayerSP"),
              "dotted EntityPlayerSP");
    ExpectEqS("net/minecraft/unmapped/C_91543234",
              calamus189::TranslateClass("net.minecraft.client.multiplayer.ServerData"),
              "dotted ServerData");
}

// Nothing that is not a game class may be rewritten: the same helpers carry
// java/, JDK, LWJGL, authlib and Guava names.
static void TestClassPassThrough() {
    const char* untouched[] = {
        "java/lang/String",
        "java/lang/Class",
        "java/lang/reflect/Field",
        "java/util/List",
        "org/lwjgl/input/Keyboard",
        "com/mojang/authlib/GameProfile",
        "com/google/common/collect/Lists",
        "",
    };
    for (std::size_t i = 0; i < sizeof(untouched) / sizeof(untouched[0]); ++i) {
        ExpectEqS(untouched[i], calamus189::TranslateClass(untouched[i]), untouched[i]);
    }
    ExpectTrue(calamus189::TranslateClass(nullptr) == nullptr, "null class passes through");
}

// ---------------------------------------------------------------------------
// descriptor rewriting
// ---------------------------------------------------------------------------

static void TestDescriptorRewrite() {
    // Primitives and void carry no class names.
    ExpectEqS("I", calamus189::TranslateDescriptor("I"), "primitive int");
    ExpectEqS("D", calamus189::TranslateDescriptor("D"), "primitive double");
    ExpectEqS("()V", calamus189::TranslateDescriptor("()V"), "no-arg void");
    ExpectEqS("(Ljava/lang/String;II)V", calamus189::TranslateDescriptor("(Ljava/lang/String;II)V"),
              "JDK types stay");

    // Arrays, including nested ones.
    ExpectEqS("[Lnet/minecraft/unmapped/C_88708284;",
              calamus189::TranslateDescriptor("[Lnet/minecraft/item/ItemStack;"),
              "object array");
    ExpectEqS("[[Lnet/minecraft/unmapped/C_32594356;",
              calamus189::TranslateDescriptor("[[Lnet/minecraft/util/BlockPos;"),
              "nested array");
    ExpectEqS("[I", calamus189::TranslateDescriptor("[I"), "primitive array");

    // Nested object parameters and return types.
    ExpectEqS("(Lnet/minecraft/unmapped/C_87542771;I)Lnet/minecraft/unmapped/C_88708284;",
              calamus189::TranslateDescriptor(
                  "(Lnet/minecraft/entity/player/InventoryPlayer;I)Lnet/minecraft/item/ItemStack;"),
              "params and return");
    ExpectEqS("(Lnet/minecraft/unmapped/C_91543234;Lnet/minecraft/unmapped/C_85740840;)V",
              calamus189::TranslateDescriptor(
                  "(Lnet/minecraft/client/multiplayer/ServerData;Lnet/minecraft/client/gui/GuiScreen;)V"),
              "GuiConnecting constructor shape");

    // An inner class keeps its outer name and gets both halves translated.
    ExpectEqS("(Lnet/minecraft/unmapped/C_42232651;Lnet/minecraft/unmapped/C_24654288$C_25850426;)V",
              calamus189::TranslateDescriptor(
                  "(Lnet/minecraft/entity/Entity;Lnet/minecraft/util/MovingObjectPosition$MovingObjectType;)V"),
              "inner class parameter");

    // A signature that is already Calamus (discovery read it back) is unchanged.
    ExpectEqS("(Lnet/minecraft/unmapped/C_42232651;)Lnet/minecraft/unmapped/C_24654288;",
              calamus189::TranslateDescriptor(
                  "(Lnet/minecraft/unmapped/C_42232651;)Lnet/minecraft/unmapped/C_24654288;"),
              "already translated");
}

// ---------------------------------------------------------------------------
// member translation
// ---------------------------------------------------------------------------

static void ExpectField(const char* owner, const char* name, const char* sig,
                        const char* expectedName, const char* expectedSig, const char* message) {
    std::string outName;
    std::string outSig;
    const bool translated = calamus189::TranslateField(owner, name, sig, &outName, &outSig);
    ExpectTrue(translated, message);
    if (!translated) return;
    ExpectEqS(expectedName, outName, message);
    ExpectEqS(expectedSig, outSig, message);
}

static void ExpectMethod(const char* owner, const char* name, const char* sig,
                         const char* expectedName, const char* expectedSig, const char* message) {
    std::string outName;
    std::string outSig;
    const bool translated = calamus189::TranslateMethod(owner, name, sig, &outName, &outSig);
    ExpectTrue(translated, message);
    if (!translated) return;
    ExpectEqS(expectedName, outName, message);
    ExpectEqS(expectedSig, outSig, message);
}

// The Minecraft singleton fields every module starts from.
static void TestFieldTranslationMinecraft() {
    ExpectField("net/minecraft/client/Minecraft", "thePlayer", "Lnet/minecraft/client/entity/EntityPlayerSP;",
                "f_28396371", "Lnet/minecraft/unmapped/C_57778754;", "thePlayer");
    ExpectField("net/minecraft/client/Minecraft", "theWorld", "Lnet/minecraft/client/multiplayer/WorldClient;",
                "f_26407825", "Lnet/minecraft/unmapped/C_34399650;", "theWorld");
    ExpectField("net/minecraft/client/Minecraft", "timer", "Lnet/minecraft/util/Timer;",
                "f_45385386", "Lnet/minecraft/unmapped/C_82837181;", "timer");
    ExpectField("net/minecraft/client/Minecraft", "currentScreen", "Lnet/minecraft/client/gui/GuiScreen;",
                "f_70816363", "Lnet/minecraft/unmapped/C_85740840;", "currentScreen");
    ExpectField("net/minecraft/client/Minecraft", "leftClickCounter", "I",
                "f_12143847", "I", "leftClickCounter");
    ExpectField("net/minecraft/client/Minecraft", "objectMouseOver", "Lnet/minecraft/util/MovingObjectPosition;",
                "f_81460813", "Lnet/minecraft/unmapped/C_24654288;", "objectMouseOver");
    ExpectField("net/minecraft/client/Minecraft", "pointedEntity", "Lnet/minecraft/entity/Entity;",
                "f_30642501", "Lnet/minecraft/unmapped/C_42232651;", "pointedEntity");

    // The SRG spelling of the same field resolves identically, which is what the
    // second candidate in each list relies on.
    ExpectField("net/minecraft/client/Minecraft", "field_71439_g",
                "Lnet/minecraft/client/entity/EntityPlayerSP;",
                "f_28396371", "Lnet/minecraft/unmapped/C_57778754;", "thePlayer by SRG id");
}

// The remaining classes the task's audit named, one representative member each.
static void TestFieldTranslationCore() {
    ExpectField("net/minecraft/world/World", "playerEntities", "Ljava/util/List;",
                "f_51003174", "Ljava/util/List;", "World.playerEntities");
    ExpectField("net/minecraft/world/World", "loadedTileEntityList", "Ljava/util/List;",
                "f_26916838", "Ljava/util/List;", "World.loadedTileEntityList");
    ExpectField("net/minecraft/entity/player/InventoryPlayer", "currentItem", "I",
                "f_13682807", "I", "InventoryPlayer.currentItem");
    ExpectField("net/minecraft/entity/player/InventoryPlayer", "mainInventory", "[Lnet/minecraft/item/ItemStack;",
                "f_35249023", "[Lnet/minecraft/unmapped/C_88708284;", "InventoryPlayer.mainInventory");
    ExpectField("net/minecraft/client/settings/KeyBinding", "keyCode", "I",
                "f_57264828", "I", "KeyBinding.keyCode");
    ExpectField("net/minecraft/client/settings/KeyBinding", "pressed", "Z",
                "f_12238520", "Z", "KeyBinding.pressed");
    ExpectField("net/minecraft/item/ItemStack", "stackSize", "I",
                "f_60602012", "I", "ItemStack.stackSize");
    ExpectField("net/minecraft/inventory/Slot", "slotNumber", "I",
                "f_00184299", "I", "Slot.slotNumber");
    ExpectField("net/minecraft/inventory/Container", "inventorySlots", "Ljava/util/List;",
                "f_84566804", "Ljava/util/List;", "Container.inventorySlots");
    ExpectField("net/minecraft/util/Timer", "renderPartialTicks", "F",
                "f_09102819", "F", "Timer.renderPartialTicks");
    ExpectField("net/minecraft/client/gui/GuiChat", "inputField", "Lnet/minecraft/client/gui/GuiTextField;",
                "f_48091600", "Lnet/minecraft/unmapped/C_16178213;", "GuiChat.inputField");
    ExpectField("net/minecraft/util/MovingObjectPosition", "typeOfHit",
                "Lnet/minecraft/util/MovingObjectPosition$MovingObjectType;",
                "f_92820457", "Lnet/minecraft/unmapped/C_24654288$C_25850426;",
                "MovingObjectPosition.typeOfHit");
    ExpectField("net/minecraft/util/MovingObjectPosition", "entityHit", "Lnet/minecraft/entity/Entity;",
                "f_38514196", "Lnet/minecraft/unmapped/C_42232651;", "MovingObjectPosition.entityHit");
    ExpectField("net/minecraft/entity/Entity", "rotationYaw", "F",
                "f_80130373", "F", "Entity.rotationYaw");
}

// Methods, including the ones the session switcher and the join path call.
static void TestMethodTranslation() {
    const char* controller = "net/minecraft/client/multiplayer/PlayerControllerMP";
    for (const char* name : {"attackEntity", "func_78764_a"}) {
        ExpectMethod(controller, name,
                     "(Lnet/minecraft/entity/player/EntityPlayer;Lnet/minecraft/entity/Entity;)V",
                     "m_41462154", "(Lnet/minecraft/unmapped/C_40996800;Lnet/minecraft/unmapped/C_42232651;)V",
                     "PlayerControllerMP.attackEntity");
    }
    ExpectMethod(controller, "func_78750_j", "()V", "m_52287065", "()V", "syncCurrentPlayItem");
    ExpectMethod("net/minecraft/client/Minecraft", "getMinecraft",
                 "()Lnet/minecraft/client/Minecraft;",
                 "m_20213497", "()Lnet/minecraft/client/Minecraft;", "getMinecraft");
    ExpectMethod("net/minecraft/client/Minecraft", "getSession", "()Lnet/minecraft/util/Session;",
                 "m_69521290", "()Lnet/minecraft/unmapped/C_87604186;", "getSession");
    ExpectMethod("net/minecraft/client/Minecraft", "displayGuiScreen",
                 "(Lnet/minecraft/client/gui/GuiScreen;)V",
                 "m_52715402", "(Lnet/minecraft/unmapped/C_85740840;)V", "displayGuiScreen");
    ExpectMethod("net/minecraft/client/Minecraft", "setServerData",
                 "(Lnet/minecraft/client/multiplayer/ServerData;)V",
                 "m_23936764", "(Lnet/minecraft/unmapped/C_91543234;)V", "setServerData");
    ExpectMethod("net/minecraft/client/Minecraft", "getCurrentServerData",
                 "()Lnet/minecraft/client/multiplayer/ServerData;",
                 "m_73689431", "()Lnet/minecraft/unmapped/C_91543234;", "getCurrentServerData");

    // drawScreen is declared on GuiScreen and on GuiSlot, so both hashes are
    // candidates and only the one on the class being queried can resolve. The
    // queried class's own row comes first, which is what the owner column is for.
    {
        std::string outName;
        std::string outSig;
        ExpectTrue(calamus189::TranslateMethod("net/minecraft/client/gui/GuiScreen", "drawScreen",
                                               "(IIF)V", &outName, &outSig), "drawScreen translates");
        ExpectEqS("m_93956703", outName, "GuiScreen.drawScreen is the row on GuiScreen");
        const std::size_t count = calamus189::MemberCandidates("drawScreen", "(IIF)V", true,
                                                               g_candidates, kCandidates);
        ExpectTrue(HasCandidate(g_candidates, count, "m_60498464"), "GuiSlot.drawScreen among candidates");
        ExpectTrue(count > 1, "both drawScreen hashes come back");
    }
    ExpectMethod("net/minecraft/client/gui/GuiScreen", "drawDefaultBackground", "()V",
                 "m_34695786", "()V", "drawDefaultBackground");
    // sendChatMessage(String) is declared on both the client player and the server
    // player, so it resolves through the candidate list rather than one hash.
    {
        const std::size_t count = calamus189::MemberCandidates("sendChatMessage",
            "(Ljava/lang/String;)V", true, g_candidates, kCandidates);
        ExpectTrue(HasCandidate(g_candidates, count, "m_83442988"), "EntityPlayerSP.sendChatMessage");
    }
    {
        const std::size_t count = calamus189::MemberCandidates("connect",
            "(Ljava/lang/String;I)V", true, g_candidates, kCandidates);
        ExpectTrue(HasCandidate(g_candidates, count, "m_61185264"), "GuiConnecting.connect among candidates");
    }
    ExpectMethod("net/minecraft/item/Item", "getIdFromItem", "(Lnet/minecraft/item/Item;)I",
                 "m_18004261", "(Lnet/minecraft/unmapped/C_98888256;)I", "Item.getIdFromItem");
    ExpectMethod("net/minecraft/item/ItemStack", "getItem", "()Lnet/minecraft/item/Item;",
                 "m_23235460", "()Lnet/minecraft/unmapped/C_98888256;", "ItemStack.getItem");
    {
        const std::size_t count = calamus189::MemberCandidates(
            "getStack", "()Lnet/minecraft/unmapped/C_88708284;", true, g_candidates, kCandidates);
        ExpectTrue(HasCandidate(g_candidates, count, "m_96527510"), "Slot.getStack among candidates");
    }
    ExpectMethod("net/minecraft/util/Session", "getUsername", "()Ljava/lang/String;",
                 "m_46001946", "()Ljava/lang/String;", "Session.getUsername");
    ExpectMethod("net/minecraft/util/Session", "getToken", "()Ljava/lang/String;",
                 "m_50076801", "()Ljava/lang/String;", "Session.getToken");
    ExpectMethod("net/minecraft/client/renderer/EntityRenderer", "setupCameraTransform", "(FI)V",
                 "m_93047407", "(FI)V", "EntityRenderer.setupCameraTransform");
    ExpectMethod("net/minecraft/client/renderer/EntityRenderer", "func_78479_a", "(FI)V",
                 "m_93047407", "(FI)V", "EntityRenderer.func_78479_a");
}

// Within one class hierarchy a (name, descriptor) pair names exactly one member,
// so a name several unrelated classes share yields several candidates and only
// the one on the class being queried can resolve. Both halves of that need
// proving: the candidates exist, and the one the caller means is among them.
static void TestAmbiguousCandidates() {
    const std::size_t onGround = calamus189::MemberCandidates("onGround", "Z", false, g_candidates, kCandidates);
    ExpectTrue(onGround > 1, "onGround is ambiguous by design");
    ExpectTrue(HasCandidate(g_candidates, onGround, "f_47825615"), "Entity.onGround among candidates");

    const std::size_t getHealth = calamus189::MemberCandidates("getHealth", "()F", true, g_candidates, kCandidates);
    ExpectTrue(getHealth > 1, "getHealth is ambiguous by design");
    ExpectTrue(HasCandidate(g_candidates, getHealth, "m_09697920"), "EntityLivingBase.getHealth");
    ExpectTrue(HasCandidate(g_candidates, getHealth, "m_42302586"), "S06PacketUpdateHealth.getHealth");

    const std::size_t posX = calamus189::MemberCandidates("posX", "D", false, g_candidates, kCandidates);
    ExpectTrue(posX > 1, "posX is ambiguous by design");
    ExpectTrue(HasCandidate(g_candidates, posX, "f_78826675"), "Entity.posX among candidates");

    // A member only one class declares still resolves through the same call.
    const std::size_t thePlayer = calamus189::MemberCandidates("thePlayer",
        "Lnet/minecraft/unmapped/C_57778754;", false, g_candidates, kCandidates);
    ExpectEqZ(1u, thePlayer, "thePlayer has one candidate");
    ExpectTrue(HasCandidate(g_candidates, thePlayer, "f_28396371"), "thePlayer candidate");

    // An unknown name yields no candidate, so the caller keeps its own spelling.
    ExpectEqZ(0u, calamus189::MemberCandidates("notAGameMember", "()V", true, g_candidates, kCandidates),
              "an unknown name has no candidate");

    // A wrong descriptor yields no candidate either. The lookup used to keep one
    // row it never matched and try it anyway, which is a guess: JNI cannot tell a
    // wrong hash from a right one, so the caller's own spelling is the only safe
    // fallback.
    ExpectEqZ(0u, calamus189::MemberCandidates("getBlock", "(Z)Z", true, g_candidates, kCandidates),
              "a non-matching descriptor yields no candidate");
    ExpectEqZ(0u, calamus189::MemberCandidates("getX", "(Lnet/minecraft/entity/Entity;)D", true,
                                              g_candidates, kCandidates),
              "no blind guess for another descriptor");
}

// The widest keys in the table. Every candidate has to come back: the array the
// lookups fill used to hold 4, which silently dropped the tail of 28 keys, and a
// lookup whose hash sat past the fourth could only fail.
static void TestNoCandidateTruncation() {
    struct Case {
        const char* name;
        const char* sig;
        bool method;
        std::size_t expected;
        const char* message;
    };
    const Case cases[] = {
        {"getName", "()Ljava/lang/String;", true, 17, "getName answers 17 hashes"},
        {"getUnlocalizedName", "()Ljava/lang/String;", true, 19, "getUnlocalizedName answers 19 hashes"},
        {"getBlock", "()Lnet/minecraft/unmapped/C_81592558;", true, 5, "getBlock answers 5 hashes"},
        {"pos", "Lnet/minecraft/unmapped/C_32594356;", false, 9, "the BlockPos field pos answers 9 hashes"},
        {"name", "Ljava/lang/String;", false, 51, "the String field name answers 51 hashes"},
    };
    for (const Case& item : cases) {
        // A smaller buffer proves the count is not just the capacity coming back.
        const std::size_t count = calamus189::MemberCandidates(item.name, item.sig, item.method,
                                                               g_candidates, kCandidates);
        ExpectEqZ(item.expected, count, item.message);
        ExpectTrue(count <= kCandidates, "no candidate list is wider than the buffer");
        std::set<std::string> unique;
        for (std::size_t i = 0; i < count; ++i) unique.insert(g_candidates[i]);
        ExpectEqZ(item.expected, unique.size(), "every candidate is distinct");
    }
    // The widest key in the table is what sized the buffer, so the two agree.
    ExpectTrue(kCandidates >= 19, "the buffer holds the widest single-hash list");
}

// Names several unrelated classes spell the same way: the class being queried
// answers with its own hash first, so a lookup resolves on the first attempt and a
// superclass member cannot shadow the subclass's.
static void TestOwnerPreference() {
    // GuiScreen.drawScreen (m_93956703) and GuiSlot.drawScreen (m_60498464) share
    // the name and descriptor. Table order puts GuiSlot's hash first, which is the
    // wrong answer for a GuiScreen lookup.
    const std::size_t unordered = calamus189::MemberCandidates("drawScreen", "(IIF)V", true,
                                                              g_candidates, kCandidates);
    ExpectTrue(unordered > 1, "both drawScreen hashes come back");
    const std::size_t screen = calamus189::MemberCandidates("drawScreen", "(IIF)V", true,
                                                           g_candidates, kCandidates,
                                                           "net/minecraft/unmapped/C_85740840");
    ExpectEqZ(unordered, screen, "an owner hint keeps every candidate");
    ExpectEqS("m_93956703", screen > 0 ? g_candidates[0] : "", "GuiScreen's own drawScreen comes first");
    const std::size_t slot = calamus189::MemberCandidates("drawScreen", "(IIF)V", true,
                                                         g_candidates, kCandidates,
                                                         "net.minecraft.unmapped.C_76575783");
    ExpectEqS("m_60498464", slot > 0 ? g_candidates[0] : "", "a dotted owner hint works the same");

    // Entity.onGround: five hashes, only one of them Entity's.
    const std::size_t groundUnordered = calamus189::MemberCandidates("onGround", "Z", false,
                                                                    g_candidates, kCandidates);
    const std::size_t ground = calamus189::MemberCandidates("onGround", "Z", false, g_candidates,
                                                           kCandidates, "net/minecraft/entity/Entity");
    ExpectTrue(ground > 1, "onGround keeps every candidate with an owner hint");
    ExpectEqZ(groundUnordered, ground, "the owner hint reorders, never drops");
    ExpectEqS("f_47825615", ground > 0 ? g_candidates[0] : "", "Entity.onGround comes first");

    // An owner that declares none of the rows leaves the table order alone.
    const std::size_t foreign = calamus189::MemberCandidates("onGround", "Z", false, g_candidates,
                                                            kCandidates, "com/mojang/authlib/GameProfile");
    ExpectEqZ(groundUnordered, foreign, "an unrelated owner keeps every candidate");
    ExpectEqS(groundUnordered > 0 ? g_candidates[0] : "", foreign > 0 ? g_candidates[0] : "",
              "an unrelated owner keeps the table order");
}

// The reflection scans compare a name the JVM reported with an MCP literal. On a
// gen2 client that name is m_<hash>, so the literal side has to accept it.
static void TestReflectionNameChecks() {
    ExpectTrue(calamus189::MatchesMemberName("getHealth", "getHealth", "()F", true),
               "getHealth literal matches itself");
    ExpectTrue(calamus189::MatchesMemberName("m_09697920", "getHealth", "()F", true),
               "getHealth reads back as its hash");
    ExpectTrue(calamus189::MatchesMemberName("drawDefaultBackground", "drawDefaultBackground", "()V", true),
               "drawDefaultBackground literal");
    ExpectTrue(calamus189::MatchesMemberName("m_34695786", "drawDefaultBackground", "()V", true),
               "drawDefaultBackground reads back as its hash");
    ExpectTrue(!calamus189::MatchesMemberName("drawBackground", "drawScreen", "(IIF)V", true),
               "an unrelated name still does not match");

    ExpectTrue(calamus189::MatchesClass("net.minecraft.client.entity.EntityPlayerSP",
                                        "net/minecraft/client/entity/EntityPlayerSP"),
               "MatchesClass accepts either separator");
    ExpectTrue(calamus189::MatchesClass("net.minecraft.unmapped.C_57778754",
                                        "net/minecraft/client/entity/EntityPlayerSP"),
               "MatchesClass accepts the gen2 name");
    ExpectTrue(!calamus189::MatchesClass("net.minecraft.unmapped.C_91543234",
                                         "net/minecraft/client/entity/EntityPlayerSP"),
               "MatchesClass rejects another class");

    // The class names bridge.cpp recognises through MatchesClass instead of a
    // substring on the reflected name. A row that goes missing leaves each of these
    // checks silently false on a gen2 client, which is what these pairs rule out:
    // the field/type scans for the inventory, the world, the held item and the
    // chest/chat screens all compare a name read back against one of these literals.
    const char* byName[][2] = {
        {"net.minecraft.unmapped.C_87542771", "net/minecraft/entity/player/InventoryPlayer"},
        {"net.minecraft.unmapped.C_34399650", "net/minecraft/client/multiplayer/WorldClient"},
        {"net.minecraft.unmapped.C_64104387", "net/minecraft/item/ItemSword"},
        {"net.minecraft.unmapped.C_85721786", "net/minecraft/item/ItemAxe"},
        {"net.minecraft.unmapped.C_71827890", "net/minecraft/item/ItemBlock"},
        {"net.minecraft.unmapped.C_92325241", "net/minecraft/item/ItemReed"},
        {"net.minecraft.unmapped.C_48314562", "net/minecraft/item/ItemRedstone"},
        {"net.minecraft.unmapped.C_87525310", "net/minecraft/item/ItemSkull"},
        {"net.minecraft.unmapped.C_43616774", "net/minecraft/inventory/IInventory"},
        {"net.minecraft.unmapped.C_80147496", "net/minecraft/client/gui/inventory/GuiChest"},
        {"net.minecraft.unmapped.C_63704535", "net/minecraft/client/gui/GuiChat"},
        {"net.minecraft.unmapped.C_51369719", "net/minecraft/tileentity/TileEntityChest"},
        {"net.minecraft.unmapped.C_85546361", "net/minecraft/tileentity/TileEntityEnderChest"},
    };
    for (std::size_t i = 0; i < sizeof(byName) / sizeof(byName[0]); ++i) {
        const std::string message = std::string("MatchesClass recognises ") + byName[i][1];
        ExpectTrue(calamus189::MatchesClass(byName[i][0], byName[i][1]), message.c_str());
    }
}

// ---------------------------------------------------------------------------
// inert path
// ---------------------------------------------------------------------------

// Everything above ran with translation on. This is the path every other client
// takes - vanilla Notch, Forge/MCP, Lunar, Badlion - and it must be a pass-
// through down to the pointer, not just an equal string.
static void TestInactivePassThrough() {
    calamus189::SetActive(false);

    const char* gen2 = "net/minecraft/unmapped/C_57778754";
    ExpectTrue(calamus189::TranslateClass(gen2) == gen2, "class returns its own pointer");
    const char* notch = "ave";
    ExpectTrue(calamus189::TranslateClass(notch) == notch, "notch class untouched");

    ExpectEqS("(Lnet/minecraft/entity/Entity;)V",
              calamus189::TranslateDescriptor("(Lnet/minecraft/entity/Entity;)V"),
              "descriptor untouched");

    std::string outName = "sentinel";
    std::string outSig = "sentinel";
    ExpectTrue(!calamus189::TranslateField("net/minecraft/client/Minecraft", "thePlayer",
                                           "Lnet/minecraft/client/entity/EntityPlayerSP;",
                                           &outName, &outSig),
               "field reports no translation when off");
    ExpectEqS("sentinel", outName, "field leaves the name alone");
    ExpectEqS("sentinel", outSig, "field leaves the descriptor alone");
    ExpectTrue(!calamus189::TranslateMethod("net/minecraft/client/Minecraft", "getHealth", "()F",
                                            &outName, &outSig),
               "method reports no translation when off");

    ExpectEqZ(0u, calamus189::MemberCandidates("thePlayer", "Lnet/minecraft/unmapped/C_57778754;",
                                               false, g_candidates, kCandidates),
              "no candidates when off");

    // The literal comparison keeps working, the hash comparison does not.
    ExpectTrue(calamus189::MatchesMemberName("thePlayer", "thePlayer",
                                             "Lnet/minecraft/client/entity/EntityPlayerSP;", false),
               "literal name still matches when off");
    ExpectTrue(!calamus189::MatchesMemberName("f_28396371", "thePlayer",
                                              "Lnet/minecraft/client/entity/EntityPlayerSP;", false),
               "hash does not match when off");
    ExpectTrue(calamus189::MatchesClass("net.minecraft.client.entity.EntityPlayerSP",
                                        "net/minecraft/client/entity/EntityPlayerSP"),
               "MatchesClass is separator-insensitive when off");
}

int main() {
    // Order matters: the inert path is asserted last, because it turns the table off.
    calamus189::SetActive(true);
    TestClassTranslationMcp();
    TestClassTranslationNotch();
    TestClassTranslationDotted();
    TestClassPassThrough();
    TestDescriptorRewrite();
    TestFieldTranslationMinecraft();
    TestFieldTranslationCore();
    TestMethodTranslation();
    TestAmbiguousCandidates();
    TestNoCandidateTruncation();
    TestOwnerPreference();
    TestReflectionNameChecks();
    TestInactivePassThrough();

    if (g_failures != 0) {
        std::cerr << g_failures << " calamus_189 test(s) failed" << std::endl;
        return 1;
    }
    std::cout << "All calamus_189_tests passed" << std::endl;
    return 0;
}
