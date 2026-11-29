#pragma once
// jni_core/calamus_189.h
// 1.8.9 Calamus gen2 ("intermediary gen2") name translation.
//
// A Calamus gen2 client is a 1.8.9 client built from Ornithe's gen2 mappings:
// the game classes, fields and methods carry stable hash names
// (net/minecraft/unmapped/C_<hash>, f_<hash>, m_<hash>) instead of the Notch
// names (ave, ave/h, ave/d) or the MCP names (Minecraft, thePlayer,
// sendChatMessage) every 1.8.9 lookup in bridge.cpp is written against.
//
// This header is the translated view of exactly those names, generated from
//     net.ornithemc:calamus-intermediary-gen2:1.8.9  (official -> intermediary)
//     de.oceanlabs.mcp:mcp:1.8.9:srg                 (official -> SRG)
//     de.oceanlabs.mcp:mcp_stable:22-1.8.9           (SRG -> MCP human names)
// by McInjector/gen_calamus_189.py; regenerate with that script, never by hand.
//
// Nothing here touches JNI, so tests/calamus_189_tests.cpp drives it directly.
// Every entry point is a pass-through while Active() is false, which is the
// state on Vanilla Notch, Forge/MCP, Lunar, Badlion and on every 26.x client:
// bridge_261.cpp never sets it and pays one predictable branch.
//
// 124 classes, 567 fields, 464 methods.

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstring>
#include <string>

namespace calamus189 {
namespace detail {

struct ClassRow {
    const char* name;   // MCP (net/minecraft/...) or Notch (ave) class name
    const char* calamus;// net/minecraft/unmapped/C_... or a kept real name
};

struct MemberRow {
    const char* name;   // MCP human name or SRG id (field_/func_)
    const char* desc;   // Calamus descriptor, or "" for any descriptor
    const char* calamus;// f_<hash> / m_<hash>
    const char* owner;  // Calamus class that declares it, "" when rows disagree
};

// 124 classes: MCP or Notch spelling -> Calamus gen2 class.
static const ClassRow kClassRows[] = {
    {"auh", "net/minecraft/unmapped/C_24654288"},
    {"aul", "net/minecraft/unmapped/C_97595263"},
    {"auo", "net/minecraft/unmapped/C_73166169"},
    {"auq$a", "net/minecraft/unmapped/C_72624737$C_57654234"},
    {"auz", "net/minecraft/unmapped/C_93577926"},
    {"avb", "net/minecraft/unmapped/C_23708450"},
    {"ave", "net/minecraft/client/Minecraft"},
    {"avh", "net/minecraft/unmapped/C_76792751"},
    {"avl", "net/minecraft/unmapped/C_82837181"},
    {"avm", "net/minecraft/unmapped/C_87604186"},
    {"avn", "net/minecraft/unmapped/C_23014920"},
    {"avo", "net/minecraft/unmapped/C_97866173"},
    {"avw", "net/minecraft/unmapped/C_16178213"},
    {"awv", "net/minecraft/unmapped/C_63704535"},
    {"awz", "net/minecraft/unmapped/C_43496149"},
    {"axu", "net/minecraft/unmapped/C_85740840"},
    {"aya", "net/minecraft/unmapped/C_95462098"},
    {"ayl", "net/minecraft/unmapped/C_87711245"},
    {"azh", "net/minecraft/unmapped/C_84978437"},
    {"bda", "net/minecraft/unmapped/C_34267874"},
    {"bdb", "net/minecraft/unmapped/C_34399650"},
    {"bdd", "net/minecraft/unmapped/C_44659182"},
    {"bde", "net/minecraft/unmapped/C_91543234"},
    {"bew", "net/minecraft/unmapped/C_57778754"},
    {"bhc", "net/minecraft/unmapped/C_73390696"},
    {"bhl", "net/minecraft/unmapped/C_86127799"},
    {"biu", "net/minecraft/unmapped/C_32232284"},
    {"bno", "net/minecraft/unmapped/C_11789134"},
    {"net/minecraft/block/Block", "net/minecraft/unmapped/C_81592558"},
    {"net/minecraft/block/BlockChest", "net/minecraft/unmapped/C_57247398"},
    {"net/minecraft/block/BlockEnderChest", "net/minecraft/unmapped/C_63498166"},
    {"net/minecraft/block/material/Material", "net/minecraft/unmapped/C_89604096"},
    {"net/minecraft/block/state/IBlockState", "net/minecraft/unmapped/C_15815210"},
    {"net/minecraft/client/audio/ISound", "net/minecraft/unmapped/C_53396390"},
    {"net/minecraft/client/audio/PositionedSoundRecord", "net/minecraft/unmapped/C_70106630"},
    {"net/minecraft/client/audio/SoundHandler", "net/minecraft/unmapped/C_95503740"},
    {"net/minecraft/client/entity/EntityPlayerSP", "net/minecraft/unmapped/C_57778754"},
    {"net/minecraft/client/gui/FontRenderer", "net/minecraft/unmapped/C_23014920"},
    {"net/minecraft/client/gui/GuiChat", "net/minecraft/unmapped/C_63704535"},
    {"net/minecraft/client/gui/GuiIngame", "net/minecraft/unmapped/C_97866173"},
    {"net/minecraft/client/gui/GuiMainMenu", "net/minecraft/unmapped/C_95462098"},
    {"net/minecraft/client/gui/GuiMultiplayer", "net/minecraft/unmapped/C_84978437"},
    {"net/minecraft/client/gui/GuiNewChat", "net/minecraft/unmapped/C_51094326"},
    {"net/minecraft/client/gui/GuiScreen", "net/minecraft/unmapped/C_85740840"},
    {"net/minecraft/client/gui/GuiTextField", "net/minecraft/unmapped/C_16178213"},
    {"net/minecraft/client/gui/inventory/GuiChest", "net/minecraft/unmapped/C_80147496"},
    {"net/minecraft/client/gui/inventory/GuiContainer", "net/minecraft/unmapped/C_87711245"},
    {"net/minecraft/client/gui/inventory/GuiInventory", "net/minecraft/unmapped/C_85589673"},
    {"net/minecraft/client/multiplayer/GuiConnecting", "net/minecraft/unmapped/C_43496149"},
    {"net/minecraft/client/multiplayer/PlayerControllerMP", "net/minecraft/unmapped/C_34267874"},
    {"net/minecraft/client/multiplayer/ServerAddress", "net/minecraft/unmapped/C_44659182"},
    {"net/minecraft/client/multiplayer/ServerData", "net/minecraft/unmapped/C_91543234"},
    {"net/minecraft/client/multiplayer/WorldClient", "net/minecraft/unmapped/C_34399650"},
    {"net/minecraft/client/network/NetHandlerPlayClient", "net/minecraft/unmapped/C_88014908"},
    {"net/minecraft/client/network/NetworkPlayerInfo", "net/minecraft/unmapped/C_97147141"},
    {"net/minecraft/client/renderer/ActiveRenderInfo", "net/minecraft/unmapped/C_93577926"},
    {"net/minecraft/client/renderer/DestroyBlockProgress", "net/minecraft/unmapped/C_58838815"},
    {"net/minecraft/client/renderer/EntityRenderer", "net/minecraft/unmapped/C_03140863"},
    {"net/minecraft/client/renderer/RenderGlobal", "net/minecraft/unmapped/C_24384787"},
    {"net/minecraft/client/renderer/entity/RenderItem", "net/minecraft/unmapped/C_84615110"},
    {"net/minecraft/client/renderer/entity/RenderManager", "net/minecraft/unmapped/C_32232284"},
    {"net/minecraft/client/settings/GameSettings", "net/minecraft/unmapped/C_76792751"},
    {"net/minecraft/client/settings/KeyBinding", "net/minecraft/unmapped/C_23708450"},
    {"net/minecraft/enchantment/EnchantmentHelper", "net/minecraft/unmapped/C_47465897"},
    {"net/minecraft/entity/Entity", "net/minecraft/unmapped/C_42232651"},
    {"net/minecraft/entity/EntityLivingBase", "net/minecraft/unmapped/C_74425583"},
    {"net/minecraft/entity/item/EntityTNTPrimed", "net/minecraft/unmapped/C_09140510"},
    {"net/minecraft/entity/player/EntityPlayer", "net/minecraft/unmapped/C_40996800"},
    {"net/minecraft/entity/player/InventoryPlayer", "net/minecraft/unmapped/C_87542771"},
    {"net/minecraft/inventory/Container", "net/minecraft/unmapped/C_46053237"},
    {"net/minecraft/inventory/IInventory", "net/minecraft/unmapped/C_43616774"},
    {"net/minecraft/inventory/Slot", "net/minecraft/unmapped/C_12356698"},
    {"net/minecraft/item/Item", "net/minecraft/unmapped/C_98888256"},
    {"net/minecraft/item/ItemAppleGold", "net/minecraft/unmapped/C_71678438"},
    {"net/minecraft/item/ItemAxe", "net/minecraft/unmapped/C_85721786"},
    {"net/minecraft/item/ItemBlock", "net/minecraft/unmapped/C_71827890"},
    {"net/minecraft/item/ItemBow", "net/minecraft/unmapped/C_76154632"},
    {"net/minecraft/item/ItemEgg", "net/minecraft/unmapped/C_54839583"},
    {"net/minecraft/item/ItemEnderPearl", "net/minecraft/unmapped/C_75579916"},
    {"net/minecraft/item/ItemExpBottle", "net/minecraft/unmapped/C_59001570"},
    {"net/minecraft/item/ItemFishingRod", "net/minecraft/unmapped/C_90405103"},
    {"net/minecraft/item/ItemPotion", "net/minecraft/unmapped/C_92086655"},
    {"net/minecraft/item/ItemRedstone", "net/minecraft/unmapped/C_48314562"},
    {"net/minecraft/item/ItemReed", "net/minecraft/unmapped/C_92325241"},
    {"net/minecraft/item/ItemSkull", "net/minecraft/unmapped/C_87525310"},
    {"net/minecraft/item/ItemSnowball", "net/minecraft/unmapped/C_87686542"},
    {"net/minecraft/item/ItemStack", "net/minecraft/unmapped/C_88708284"},
    {"net/minecraft/item/ItemSword", "net/minecraft/unmapped/C_64104387"},
    {"net/minecraft/network/Packet", "net/minecraft/unmapped/C_03562565"},
    {"net/minecraft/network/play/client/C02PacketUseEntity", "net/minecraft/unmapped/C_94816707"},
    {"net/minecraft/network/play/client/C02PacketUseEntity$Action", "net/minecraft/unmapped/C_94816707$C_11587539"},
    {"net/minecraft/network/play/client/C03PacketPlayer", "net/minecraft/unmapped/C_20099658"},
    {"net/minecraft/network/play/client/C07PacketPlayerDigging", "net/minecraft/unmapped/C_98608386"},
    {"net/minecraft/network/play/client/C07PacketPlayerDigging$Action", "net/minecraft/unmapped/C_98608386$C_61305662"},
    {"net/minecraft/network/play/client/C08PacketPlayerBlockPlacement", "net/minecraft/unmapped/C_18902094"},
    {"net/minecraft/network/play/client/C09PacketHeldItemChange", "net/minecraft/unmapped/C_21412062"},
    {"net/minecraft/potion/Potion", "net/minecraft/unmapped/C_26934808"},
    {"net/minecraft/potion/PotionEffect", "net/minecraft/unmapped/C_30281404"},
    {"net/minecraft/scoreboard/ScorePlayerTeam", "net/minecraft/unmapped/C_97595263"},
    {"net/minecraft/scoreboard/Scoreboard", "net/minecraft/unmapped/C_73166169"},
    {"net/minecraft/scoreboard/Team$EnumVisible", "net/minecraft/unmapped/C_72624737$C_57654234"},
    {"net/minecraft/tileentity/TileEntity", "net/minecraft/unmapped/C_40735137"},
    {"net/minecraft/tileentity/TileEntityChest", "net/minecraft/unmapped/C_51369719"},
    {"net/minecraft/tileentity/TileEntityEnderChest", "net/minecraft/unmapped/C_85546361"},
    {"net/minecraft/util/AxisAlignedBB", "net/minecraft/unmapped/C_82690114"},
    {"net/minecraft/util/BlockPos", "net/minecraft/unmapped/C_32594356"},
    {"net/minecraft/util/EnumFacing", "net/minecraft/unmapped/C_28786548"},
    {"net/minecraft/util/IChatComponent", "net/minecraft/unmapped/C_95231345"},
    {"net/minecraft/util/MovingObjectPosition", "net/minecraft/unmapped/C_24654288"},
    {"net/minecraft/util/MovingObjectPosition$MovingObjectType", "net/minecraft/unmapped/C_24654288$C_25850426"},
    {"net/minecraft/util/ResourceLocation", "net/minecraft/unmapped/C_22168528"},
    {"net/minecraft/util/Session", "net/minecraft/unmapped/C_87604186"},
    {"net/minecraft/util/Timer", "net/minecraft/unmapped/C_82837181"},
    {"net/minecraft/util/Vec3", "net/minecraft/unmapped/C_94584382"},
    {"net/minecraft/util/Vec3i", "net/minecraft/unmapped/C_93816630"},
    {"net/minecraft/world/World", "net/minecraft/unmapped/C_64041439"},
    {"net/minecraft/world/chunk/Chunk", "net/minecraft/unmapped/C_14917579"},
    {"net/minecraft/world/chunk/storage/ExtendedBlockStorage", "net/minecraft/unmapped/C_56057114"},
    {"wm", "net/minecraft/unmapped/C_87542771"},
    {"xi", "net/minecraft/unmapped/C_46053237"},
    {"yg", "net/minecraft/unmapped/C_12356698"},
    {"yo", "net/minecraft/unmapped/C_71827890"},
    {"zw", "net/minecraft/unmapped/C_98888256"},
    {"zx", "net/minecraft/unmapped/C_88708284"},
};

// 567 fields: MCP human name or SRG id -> Calamus gen2 hash. An empty
// descriptor means the name resolves to the same hash whatever the descriptor;
// the owner is the class that declares it, empty when unrelated rows share one hash.
static const MemberRow kFieldRows[] = {
    {"ALWAYS", "", "f_06524193", "net/minecraft/unmapped/C_72624737$C_57654234"},
    {"ATTACK", "", "f_13181237", "net/minecraft/unmapped/C_94816707$C_11587539"},
    {"DOWN", "", "f_49145803", "net/minecraft/unmapped/C_28786548"},
    {"ENTITY", "", "f_19478796", "net/minecraft/unmapped/C_24654288$C_25850426"},
    {"MISS", "", "f_05942551", "net/minecraft/unmapped/C_24654288$C_25850426"},
    {"MODELVIEW", "", "f_67310505", "net/minecraft/unmapped/C_93577926"},
    {"NEVER", "", "f_95438097", "net/minecraft/unmapped/C_72624737$C_57654234"},
    {"ORIGIN", "", "f_39884733", "net/minecraft/unmapped/C_32594356"},
    {"PROJECTION", "", "f_04121695", "net/minecraft/unmapped/C_93577926"},
    {"RELEASE_USE_ITEM", "", "f_00213045", "net/minecraft/unmapped/C_98608386$C_61305662"},
    {"a", "", "f_77659913", "net/minecraft/unmapped/C_22977370"},
    {"blindness", "", "f_80991810", "net/minecraft/unmapped/C_26934808"},
    {"bow", "", "f_09748618", "net/minecraft/unmapped/C_97448347"},
    {"chatLines", "", "f_59243976", "net/minecraft/unmapped/C_51094326"},
    {"curBlockDamageMP", "", "f_65470646", "net/minecraft/unmapped/C_34267874"},
    {"currentBlock", "", "f_51411759", "net/minecraft/unmapped/C_34267874"},
    {"currentItem", "I", "f_13682807", "net/minecraft/unmapped/C_87542771"},
    {"currentItem", "I", "f_21517370", "net/minecraft/unmapped/C_18608044"},
    {"currentPlayerItem", "", "f_08673889", "net/minecraft/unmapped/C_34267874"},
    {"currentScreen", "", "f_70816363", "net/minecraft/client/Minecraft"},
    {"damagedBlocks", "", "f_79069085", "net/minecraft/unmapped/C_24384787"},
    {"diamond", "", "f_74174800", "net/minecraft/unmapped/C_97448347"},
    {"displayName", "Lnet/minecraft/unmapped/C_95231345;", "f_26666308", "net/minecraft/unmapped/C_97147141"},
    {"displayName", "Lnet/minecraft/unmapped/C_95231345;", "f_39832786", "net/minecraft/unmapped/C_24757723"},
    {"displayName", "Lnet/minecraft/unmapped/C_95231345;", "f_90068755", "net/minecraft/unmapped/C_70759607$C_05019996"},
    {"displayedTitle", "", "f_53236833", "net/minecraft/unmapped/C_97866173"},
    {"distance", "", "f_04220077", "net/minecraft/unmapped/C_75192339"},
    {"drawnChatLines", "", "f_88224172", "net/minecraft/unmapped/C_51094326"},
    {"elapsedPartialTicks", "", "f_15357361", "net/minecraft/unmapped/C_82837181"},
    {"entityHit", "", "f_38514196", "net/minecraft/unmapped/C_24654288"},
    {"entityRenderer", "", "f_19113424", "net/minecraft/client/Minecraft"},
    {"field_111173_c", "Ljava/lang/String;", "f_00297952", "net/minecraft/unmapped/C_28786548$C_08529626"},
    {"field_111173_c", "Ljava/lang/String;", "f_08104412", "net/minecraft/unmapped/C_96444008$C_74313310"},
    {"field_111173_c", "Ljava/lang/String;", "f_11036684", "net/minecraft/unmapped/C_25664286$C_59426336"},
    {"field_111173_c", "Ljava/lang/String;", "f_11583169", "net/minecraft/unmapped/C_21479319$C_05384416"},
    {"field_111173_c", "Ljava/lang/String;", "f_13953063", "net/minecraft/unmapped/C_62864401"},
    {"field_111173_c", "Ljava/lang/String;", "f_14044850", "net/minecraft/unmapped/C_02333628$C_21994671"},
    {"field_111173_c", "Ljava/lang/String;", "f_14601547", "net/minecraft/unmapped/C_55476890"},
    {"field_111173_c", "Ljava/lang/String;", "f_16339084", "net/minecraft/unmapped/C_68680121$C_67317087"},
    {"field_111173_c", "Ljava/lang/String;", "f_16853632", "net/minecraft/unmapped/C_98399068"},
    {"field_111173_c", "Ljava/lang/String;", "f_17267923", "net/minecraft/unmapped/C_39151940$C_38410457"},
    {"field_111173_c", "Ljava/lang/String;", "f_21771911", "net/minecraft/unmapped/C_03839261$C_29522474"},
    {"field_111173_c", "Ljava/lang/String;", "f_22969422", "net/minecraft/unmapped/C_23747458"},
    {"field_111173_c", "Ljava/lang/String;", "f_24979365", "net/minecraft/unmapped/C_81168785$C_65713909"},
    {"field_111173_c", "Ljava/lang/String;", "f_27586519", "net/minecraft/unmapped/C_69835601$C_91868603"},
    {"field_111173_c", "Ljava/lang/String;", "f_28002577", "net/minecraft/unmapped/C_52791181"},
    {"field_111173_c", "Ljava/lang/String;", "f_32581780", "net/minecraft/unmapped/C_95568557$C_36953765"},
    {"field_111173_c", "Ljava/lang/String;", "f_32964218", "net/minecraft/unmapped/C_29334217$C_58918003"},
    {"field_111173_c", "Ljava/lang/String;", "f_37188253", "net/minecraft/unmapped/C_11340426$C_57616641"},
    {"field_111173_c", "Ljava/lang/String;", "f_42523508", "net/minecraft/unmapped/C_07874483$C_05906263"},
    {"field_111173_c", "Ljava/lang/String;", "f_42618435", "net/minecraft/unmapped/C_44663923$C_95214339"},
    {"field_111173_c", "Ljava/lang/String;", "f_42766625", "net/minecraft/unmapped/C_47681290$C_78736975"},
    {"field_111173_c", "Ljava/lang/String;", "f_45774330", "net/minecraft/unmapped/C_24720596"},
    {"field_111173_c", "Ljava/lang/String;", "f_46469603", "net/minecraft/unmapped/C_97987537$C_65447211"},
    {"field_111173_c", "Ljava/lang/String;", "f_50603006", "net/minecraft/unmapped/C_11520433$C_95782144"},
    {"field_111173_c", "Ljava/lang/String;", "f_50791677", "net/minecraft/unmapped/C_60248056$C_85190492"},
    {"field_111173_c", "Ljava/lang/String;", "f_50977560", "net/minecraft/unmapped/C_72517745$C_16406913"},
    {"field_111173_c", "Ljava/lang/String;", "f_51175179", "net/minecraft/unmapped/C_16346676$C_06478485"},
    {"field_111173_c", "Ljava/lang/String;", "f_54799227", "net/minecraft/unmapped/C_75957563$C_68309369"},
    {"field_111173_c", "Ljava/lang/String;", "f_54855468", "net/minecraft/unmapped/C_42856767$C_78442035"},
    {"field_111173_c", "Ljava/lang/String;", "f_55705162", "net/minecraft/unmapped/C_28786548"},
    {"field_111173_c", "Ljava/lang/String;", "f_57508434", "net/minecraft/unmapped/C_85460302"},
    {"field_111173_c", "Ljava/lang/String;", "f_59940592", "net/minecraft/unmapped/C_30593188"},
    {"field_111173_c", "Ljava/lang/String;", "f_62583861", "net/minecraft/unmapped/C_61522066"},
    {"field_111173_c", "Ljava/lang/String;", "f_63809325", "net/minecraft/unmapped/C_72656699"},
    {"field_111173_c", "Ljava/lang/String;", "f_64673605", "net/minecraft/unmapped/C_62524457$C_61024993"},
    {"field_111173_c", "Ljava/lang/String;", "f_64732375", "net/minecraft/unmapped/C_51265047$C_25527418"},
    {"field_111173_c", "Ljava/lang/String;", "f_65938743", "net/minecraft/unmapped/C_18072592"},
    {"field_111173_c", "Ljava/lang/String;", "f_71344147", "net/minecraft/unmapped/C_13231860$C_68797768"},
    {"field_111173_c", "Ljava/lang/String;", "f_74265417", "net/minecraft/unmapped/C_58157882$C_16326420"},
    {"field_111173_c", "Ljava/lang/String;", "f_79127100", "net/minecraft/unmapped/C_06007608$C_36868821"},
    {"field_111173_c", "Ljava/lang/String;", "f_80095493", "net/minecraft/unmapped/C_47002140"},
    {"field_111173_c", "Ljava/lang/String;", "f_80319165", "net/minecraft/unmapped/C_26934808"},
    {"field_111173_c", "Ljava/lang/String;", "f_82204570", "net/minecraft/unmapped/C_13231860$C_00718292"},
    {"field_111173_c", "Ljava/lang/String;", "f_82577218", "net/minecraft/unmapped/C_65971603$C_46966919"},
    {"field_111173_c", "Ljava/lang/String;", "f_82850496", "net/minecraft/unmapped/C_33141561$C_60704254"},
    {"field_111173_c", "Ljava/lang/String;", "f_87313870", "net/minecraft/unmapped/C_21700931$C_17072658"},
    {"field_111173_c", "Ljava/lang/String;", "f_90312985", "net/minecraft/unmapped/C_05062620"},
    {"field_111173_c", "Ljava/lang/String;", "f_91305013", "net/minecraft/unmapped/C_49122968"},
    {"field_111173_c", "Ljava/lang/String;", "f_97424752", "net/minecraft/unmapped/C_97645581$C_40495590"},
    {"field_111173_c", "Ljava/lang/String;", "f_98616623", "net/minecraft/unmapped/C_68226429"},
    {"field_111173_c", "Ljava/lang/String;", "f_99999766", "net/minecraft/unmapped/C_65583979$C_50682869"},
    {"field_130223_c", "I", "f_05230747", "net/minecraft/unmapped/C_85740840"},
    {"field_130223_c", "I", "f_29123894", "net/minecraft/unmapped/C_68412326$C_53232530"},
    {"field_130223_c", "I", "f_29474499", "net/minecraft/unmapped/C_15723796"},
    {"field_130223_c", "I", "f_32805192", "net/minecraft/unmapped/C_76575783"},
    {"field_130223_c", "I", "f_57472450", "net/minecraft/unmapped/C_10553137$C_63455388"},
    {"field_130223_c", "I", "f_62552009", "net/minecraft/unmapped/C_74688326"},
    {"field_130223_c", "I", "f_63065497", "net/minecraft/unmapped/C_16178213"},
    {"field_130223_c", "I", "f_64784750", "net/minecraft/unmapped/C_85125467"},
    {"field_130223_c", "I", "f_73900211", "net/minecraft/realms/RealmsScreen"},
    {"field_130223_c", "I", "f_81613396", "net/minecraft/unmapped/C_66554568"},
    {"field_130223_c", "I", "f_87889368", "net/minecraft/unmapped/C_68412326$C_87088537"},
    {"field_130224_d", "I", "f_00173992", "net/minecraft/unmapped/C_85125467"},
    {"field_130224_d", "I", "f_06406560", "net/minecraft/unmapped/C_10553137$C_63455388"},
    {"field_130224_d", "I", "f_07021018", "net/minecraft/unmapped/C_85740840"},
    {"field_130224_d", "I", "f_30184164", "net/minecraft/unmapped/C_16178213"},
    {"field_130224_d", "I", "f_30558827", "net/minecraft/unmapped/C_92307791$C_89391134"},
    {"field_130224_d", "I", "f_40739294", "net/minecraft/unmapped/C_68412326$C_87088537"},
    {"field_130224_d", "I", "f_41056205", "net/minecraft/unmapped/C_76575783"},
    {"field_130224_d", "I", "f_62314747", "net/minecraft/unmapped/C_66554568"},
    {"field_130224_d", "I", "f_64542188", "net/minecraft/unmapped/C_15723796"},
    {"field_130224_d", "I", "f_70150026", "net/minecraft/unmapped/C_28898744"},
    {"field_130224_d", "I", "f_79100869", "net/minecraft/unmapped/C_74688326"},
    {"field_130224_d", "I", "f_88236273", "net/minecraft/realms/RealmsScreen"},
    {"field_130224_d", "I", "f_99170546", "net/minecraft/unmapped/C_68412326$C_53232530"},
    {"field_145858_a", "", "f_37889412", "net/minecraft/unmapped/C_88996113$C_89435341"},
    {"field_145900_a", "Lnet/minecraft/unmapped/C_87542771;", "f_29439708", "net/minecraft/unmapped/C_40996800"},
    {"field_146216_j", "Ljava/lang/String;", "f_05753563", "net/minecraft/unmapped/C_69136080"},
    {"field_146216_j", "Ljava/lang/String;", "f_07858179", "net/minecraft/unmapped/C_16178213"},
    {"field_146252_h", "", "f_59243976", "net/minecraft/unmapped/C_51094326"},
    {"field_146253_i", "", "f_88224172", "net/minecraft/unmapped/C_51094326"},
    {"field_146289_q", "Lnet/minecraft/unmapped/C_23014920;", "f_11884601", "net/minecraft/unmapped/C_85740840"},
    {"field_146289_q", "Lnet/minecraft/unmapped/C_23014920;", "f_21497584", "net/minecraft/client/Minecraft"},
    {"field_146294_l", "", "f_05230747", "net/minecraft/unmapped/C_85740840"},
    {"field_146295_m", "", "f_07021018", "net/minecraft/unmapped/C_85740840"},
    {"field_146415_a", "", "f_48091600", "net/minecraft/unmapped/C_63704535"},
    {"field_147002_h", "", "f_76651046", "net/minecraft/unmapped/C_87711245"},
    {"field_147002_h", "Ljava/util/List;", "f_84566804", "net/minecraft/unmapped/C_46053237"},
    {"field_147002_h", "Lnet/minecraft/unmapped/C_46053237;", "f_76651046", "net/minecraft/unmapped/C_87711245"},
    {"field_147003_i", "", "f_86721753", "net/minecraft/unmapped/C_87711245"},
    {"field_147009_r", "", "f_86953664", "net/minecraft/unmapped/C_87711245"},
    {"field_147125_j", "", "f_30642501", "net/minecraft/client/Minecraft"},
    {"field_147125_j", "Lnet/minecraft/unmapped/C_42232651;", "f_30642501", "net/minecraft/client/Minecraft"},
    {"field_147125_j", "Lnet/minecraft/unmapped/C_42232651;", "f_37411277", "net/minecraft/unmapped/C_32232284"},
    {"field_147125_j", "Lnet/minecraft/unmapped/C_42232651;", "f_53007848", "net/minecraft/unmapped/C_03140863"},
    {"field_147482_g", "", "f_26916838", "net/minecraft/unmapped/C_64041439"},
    {"field_147663_c", "F", "f_01182615", "net/minecraft/unmapped/C_24866764"},
    {"field_147663_c", "F", "f_15431460", "net/minecraft/unmapped/C_65971603$C_46966919"},
    {"field_147663_c", "F", "f_72152582", "net/minecraft/unmapped/C_20099658"},
    {"field_147663_c", "F", "f_79802412", "net/minecraft/unmapped/C_75661129"},
    {"field_147669_l", "", "f_04220077", "net/minecraft/unmapped/C_75192339"},
    {"field_148151_d", "", "f_07002451", "net/minecraft/unmapped/C_76575783"},
    {"field_148152_e", "", "f_75523779", "net/minecraft/unmapped/C_76575783"},
    {"field_148894_a", "I", "f_02223463", "net/minecraft/unmapped/C_75191757"},
    {"field_148894_a", "I", "f_04304146", "net/minecraft/unmapped/C_77068734"},
    {"field_148894_a", "I", "f_04984862", "net/minecraft/unmapped/C_84972798"},
    {"field_148894_a", "I", "f_13160979", "net/minecraft/unmapped/C_37565076"},
    {"field_148894_a", "I", "f_17086432", "net/minecraft/unmapped/C_43177000"},
    {"field_148894_a", "I", "f_19761254", "net/minecraft/unmapped/C_31847740"},
    {"field_148894_a", "I", "f_46606448", "net/minecraft/unmapped/C_78726810"},
    {"field_148894_a", "I", "f_50584332", "net/minecraft/unmapped/C_27747732"},
    {"field_148894_a", "I", "f_66294390", "net/minecraft/unmapped/C_46053237"},
    {"field_148894_a", "I", "f_86567578", "net/minecraft/unmapped/C_07273679"},
    {"field_148894_a", "I", "f_86643219", "net/minecraft/unmapped/C_88033048"},
    {"field_148936_d", "F", "f_04590499", "net/minecraft/unmapped/C_24866764"},
    {"field_148936_d", "F", "f_08199781", "net/minecraft/unmapped/C_20099658"},
    {"field_148959_h", "I", "f_13682807", "net/minecraft/unmapped/C_87542771"},
    {"field_148959_h", "I", "f_21517370", "net/minecraft/unmapped/C_18608044"},
    {"field_148988_d", "D", "f_25002285", "net/minecraft/unmapped/C_86243658"},
    {"field_148988_d", "D", "f_29606711", "net/minecraft/unmapped/C_04411667"},
    {"field_148988_d", "D", "f_76750506", "net/minecraft/unmapped/C_35249531"},
    {"field_148988_d", "D", "f_97691941", "net/minecraft/unmapped/C_42232651"},
    {"field_148990_b", "D", "f_47628182", "net/minecraft/unmapped/C_86243658"},
    {"field_148990_b", "D", "f_53780942", "net/minecraft/unmapped/C_04411667"},
    {"field_148990_b", "D", "f_63269372", "net/minecraft/unmapped/C_35249531"},
    {"field_148990_b", "D", "f_78826675", "net/minecraft/unmapped/C_42232651"},
    {"field_148991_c", "D", "f_20219197", "net/minecraft/unmapped/C_35249531"},
    {"field_148991_c", "D", "f_31030949", "net/minecraft/unmapped/C_42232651"},
    {"field_148991_c", "D", "f_42753572", "net/minecraft/unmapped/C_86243658"},
    {"field_148991_c", "D", "f_72499918", "net/minecraft/unmapped/C_04411667"},
    {"field_149232_d", "D", "f_30917173", "net/minecraft/unmapped/C_64070979"},
    {"field_149232_d", "D", "f_88390642", "net/minecraft/unmapped/C_94584382"},
    {"field_149234_b", "D", "f_74958196", "net/minecraft/unmapped/C_64070979"},
    {"field_149234_b", "D", "f_96140729", "net/minecraft/unmapped/C_94584382"},
    {"field_149235_c", "D", "f_95060918", "net/minecraft/unmapped/C_94584382"},
    {"field_149235_c", "D", "f_99083750", "net/minecraft/unmapped/C_64070979"},
    {"field_149318_b", "Lnet/minecraft/unmapped/C_95231345;", "f_26666308", "net/minecraft/unmapped/C_97147141"},
    {"field_149318_b", "Lnet/minecraft/unmapped/C_95231345;", "f_39832786", "net/minecraft/unmapped/C_24757723"},
    {"field_149318_b", "Lnet/minecraft/unmapped/C_95231345;", "f_90068755", "net/minecraft/unmapped/C_70759607$C_05019996"},
    {"field_149414_d", "D", "f_21201587", "net/minecraft/unmapped/C_42232651"},
    {"field_149414_d", "D", "f_89068833", "net/minecraft/unmapped/C_77505663"},
    {"field_149415_b", "D", "f_24826402", "net/minecraft/unmapped/C_42232651"},
    {"field_149416_c", "D", "f_35148123", "net/minecraft/unmapped/C_42232651"},
    {"field_149473_f", "", "f_72152582", "net/minecraft/unmapped/C_20099658"},
    {"field_149474_g", "Z", "f_21335956", "net/minecraft/unmapped/C_20099658"},
    {"field_149474_g", "Z", "f_38615715", "net/minecraft/unmapped/C_77505663"},
    {"field_149474_g", "Z", "f_47825615", "net/minecraft/unmapped/C_42232651"},
    {"field_149474_g", "Z", "f_85477293", "net/minecraft/unmapped/C_14614014"},
    {"field_149474_g", "Z", "f_86989131", "net/minecraft/unmapped/C_48216712"},
    {"field_149476_e", "", "f_08199781", "net/minecraft/unmapped/C_20099658"},
    {"field_149481_i", "", "f_12764789", "net/minecraft/unmapped/C_20099658"},
    {"field_149754_D", "D", "f_37253879", "net/minecraft/unmapped/C_81592558"},
    {"field_149754_D", "D", "f_85940458", "net/minecraft/unmapped/C_82690114"},
    {"field_149755_E", "D", "f_38964709", "net/minecraft/unmapped/C_81592558"},
    {"field_149755_E", "D", "f_89130367", "net/minecraft/unmapped/C_82690114"},
    {"field_149756_F", "D", "f_93913410", "net/minecraft/unmapped/C_81592558"},
    {"field_149756_F", "D", "f_98553650", "net/minecraft/unmapped/C_82690114"},
    {"field_149757_G", "D", "f_01628275", "net/minecraft/unmapped/C_81592558"},
    {"field_149757_G", "D", "f_24562106", "net/minecraft/unmapped/C_82690114"},
    {"field_149759_B", "D", "f_74837862", "net/minecraft/unmapped/C_81592558"},
    {"field_149759_B", "D", "f_87518512", "net/minecraft/unmapped/C_82690114"},
    {"field_149760_C", "D", "f_00542268", "net/minecraft/unmapped/C_81592558"},
    {"field_149760_C", "D", "f_80314167", "net/minecraft/unmapped/C_82690114"},
    {"field_150267_b", "", "f_05753563", "net/minecraft/unmapped/C_69136080"},
    {"field_150348_b", "", "f_55862445", "net/minecraft/unmapped/C_53524147"},
    {"field_150406_ce", "", "f_61414588", "net/minecraft/unmapped/C_53524147"},
    {"field_151031_f", "", "f_09748618", "net/minecraft/unmapped/C_97448347"},
    {"field_151045_i", "", "f_74174800", "net/minecraft/unmapped/C_97448347"},
    {"field_151444_V", "", "f_50204069", "net/minecraft/unmapped/C_76792751"},
    {"field_151573_f", "", "f_16486116", "net/minecraft/unmapped/C_89604096"},
    {"field_151575_d", "", "f_60980542", "net/minecraft/unmapped/C_89604096"},
    {"field_174879_c", "", "f_71844426", "net/minecraft/unmapped/C_40735137"},
    {"field_174879_c", "Lnet/minecraft/unmapped/C_32594356;", "f_06436585", "net/minecraft/unmapped/C_97680019"},
    {"field_174879_c", "Lnet/minecraft/unmapped/C_32594356;", "f_58360366", "net/minecraft/unmapped/C_48330021"},
    {"field_174879_c", "Lnet/minecraft/unmapped/C_32594356;", "f_60295035", "net/minecraft/unmapped/C_02333628$C_92241048"},
    {"field_174879_c", "Lnet/minecraft/unmapped/C_32594356;", "f_69360005", "net/minecraft/unmapped/C_21095918"},
    {"field_174879_c", "Lnet/minecraft/unmapped/C_32594356;", "f_71844426", "net/minecraft/unmapped/C_40735137"},
    {"field_174879_c", "Lnet/minecraft/unmapped/C_32594356;", "f_71958743", "net/minecraft/unmapped/C_67507395$C_70237234"},
    {"field_174879_c", "Lnet/minecraft/unmapped/C_32594356;", "f_74047124", "net/minecraft/unmapped/C_39000935$C_96911915"},
    {"field_174879_c", "Lnet/minecraft/unmapped/C_32594356;", "f_76349144", "net/minecraft/unmapped/C_64626110"},
    {"field_174879_c", "Lnet/minecraft/unmapped/C_32594356;", "f_97650835", "net/minecraft/unmapped/C_02033229$C_70763840"},
    {"field_175010_j", "Lnet/minecraft/unmapped/C_32232284;", "f_25770364", "net/minecraft/client/Minecraft"},
    {"field_175010_j", "Lnet/minecraft/unmapped/C_32232284;", "f_35951631", "net/minecraft/unmapped/C_35412243"},
    {"field_175010_j", "Lnet/minecraft/unmapped/C_32232284;", "f_55826321", "net/minecraft/unmapped/C_24384787"},
    {"field_175010_j", "Lnet/minecraft/unmapped/C_32232284;", "f_93698334", "net/minecraft/unmapped/C_53593123"},
    {"field_175026_b", "Lnet/minecraft/unmapped/C_76792751;", "f_29295226", "net/minecraft/unmapped/C_08381405"},
    {"field_175026_b", "Lnet/minecraft/unmapped/C_76792751;", "f_58088711", "net/minecraft/client/Minecraft"},
    {"field_175026_b", "Lnet/minecraft/unmapped/C_76792751;", "f_95382009", "net/minecraft/unmapped/C_57103744"},
    {"field_175201_x", "", "f_53236833", "net/minecraft/unmapped/C_97866173"},
    {"field_175616_W", "", "f_25770364", "net/minecraft/client/Minecraft"},
    {"field_175622_Z", "", "f_63700667", "net/minecraft/client/Minecraft"},
    {"field_177992_a", "", "f_39884733", "net/minecraft/unmapped/C_32594356"},
    {"field_178169_a", "Lnet/minecraft/unmapped/C_24384787;", "f_19596727", "net/minecraft/unmapped/C_61390454"},
    {"field_178169_a", "Lnet/minecraft/unmapped/C_24384787;", "f_48619021", "net/minecraft/client/Minecraft"},
    {"field_178169_a", "Lnet/minecraft/unmapped/C_24384787;", "f_61747675", "net/minecraft/unmapped/C_68333747"},
    {"field_178752_a", "Lnet/minecraft/unmapped/C_87604186;", "f_69329575", "net/minecraft/client/Minecraft"},
    {"field_178752_a", "Lnet/minecraft/unmapped/C_87604186;", "f_91391412", "net/minecraft/unmapped/C_10553137$C_60306591"},
    {"field_178783_e", "", "f_40347197", "net/minecraft/unmapped/C_24654288"},
    {"field_178812_b", "", "f_67310505", "net/minecraft/unmapped/C_93577926"},
    {"field_178813_c", "", "f_04121695", "net/minecraft/unmapped/C_93577926"},
    {"field_178895_c", "", "f_51411759", "net/minecraft/unmapped/C_34267874"},
    {"field_179061_d", "", "f_55170129", "net/minecraft/unmapped/C_37925375$C_12714556"},
    {"field_179713_c", "Lnet/minecraft/unmapped/C_94584382;", "f_10419901", "net/minecraft/unmapped/C_94816707"},
    {"field_179713_c", "Lnet/minecraft/unmapped/C_94584382;", "f_94083482", "net/minecraft/unmapped/C_24654288"},
    {"field_179993_b", "", "f_13562634", "net/minecraft/unmapped/C_05872983"},
    {"field_180247_b", "", "f_64835393", "net/minecraft/unmapped/C_58838815"},
    {"field_180314_l", "", "f_73649798", "net/minecraft/unmapped/C_24720596"},
    {"field_70122_E", "", "f_47825615", "net/minecraft/unmapped/C_42232651"},
    {"field_70125_A", "", "f_03549461", "net/minecraft/unmapped/C_42232651"},
    {"field_70136_U", "", "f_84066837", "net/minecraft/unmapped/C_42232651"},
    {"field_70137_T", "", "f_93723721", "net/minecraft/unmapped/C_42232651"},
    {"field_70142_S", "", "f_09368719", "net/minecraft/unmapped/C_42232651"},
    {"field_70154_o", "", "f_03824457", "net/minecraft/unmapped/C_42232651"},
    {"field_70159_w", "", "f_24826402", "net/minecraft/unmapped/C_42232651"},
    {"field_70161_v", "", "f_97691941", "net/minecraft/unmapped/C_42232651"},
    {"field_70163_u", "", "f_31030949", "net/minecraft/unmapped/C_42232651"},
    {"field_70165_t", "", "f_78826675", "net/minecraft/unmapped/C_42232651"},
    {"field_70166_s", "", "f_88346412", "net/minecraft/unmapped/C_42232651"},
    {"field_70167_r", "", "f_90348373", "net/minecraft/unmapped/C_42232651"},
    {"field_70169_q", "", "f_59999765", "net/minecraft/unmapped/C_42232651"},
    {"field_70173_aa", "", "f_41909716", "net/minecraft/unmapped/C_42232651"},
    {"field_70177_z", "", "f_80130373", "net/minecraft/unmapped/C_42232651"},
    {"field_70179_y", "", "f_21201587", "net/minecraft/unmapped/C_42232651"},
    {"field_70181_x", "", "f_35148123", "net/minecraft/unmapped/C_42232651"},
    {"field_70461_c", "", "f_13682807", "net/minecraft/unmapped/C_87542771"},
    {"field_70462_a", "", "f_35249023", "net/minecraft/unmapped/C_87542771"},
    {"field_70475_c", "Lnet/minecraft/unmapped/C_57778754;", "f_28396371", "net/minecraft/client/Minecraft"},
    {"field_70516_a", "", "f_25392235", "net/minecraft/unmapped/C_09140510"},
    {"field_70737_aN", "", "f_51635995", "net/minecraft/unmapped/C_74425583"},
    {"field_70759_as", "", "f_50412996", "net/minecraft/unmapped/C_74425583"},
    {"field_70761_aq", "", "f_21972499", "net/minecraft/unmapped/C_74425583"},
    {"field_71071_by", "", "f_29439708", "net/minecraft/unmapped/C_40996800"},
    {"field_71428_T", "", "f_45385386", "net/minecraft/client/Minecraft"},
    {"field_71429_W", "", "f_12143847", "net/minecraft/client/Minecraft"},
    {"field_71432_P", "", "f_33079084", "net/minecraft/client/Minecraft"},
    {"field_71438_f", "", "f_48619021", "net/minecraft/client/Minecraft"},
    {"field_71439_g", "", "f_28396371", "net/minecraft/client/Minecraft"},
    {"field_71441_e", "", "f_26407825", "net/minecraft/client/Minecraft"},
    {"field_71441_e", "Lnet/minecraft/unmapped/C_34399650;", "f_26407825", "net/minecraft/client/Minecraft"},
    {"field_71441_e", "Lnet/minecraft/unmapped/C_34399650;", "f_61719522", "net/minecraft/unmapped/C_24384787"},
    {"field_71442_b", "", "f_17639899", "net/minecraft/client/Minecraft"},
    {"field_71456_v", "", "f_28235293", "net/minecraft/client/Minecraft"},
    {"field_71460_t", "", "f_19113424", "net/minecraft/client/Minecraft"},
    {"field_71462_r", "", "f_70816363", "net/minecraft/client/Minecraft"},
    {"field_71467_ac", "", "f_98934656", "net/minecraft/client/Minecraft"},
    {"field_71474_y", "", "f_58088711", "net/minecraft/client/Minecraft"},
    {"field_71476_x", "", "f_81460813", "net/minecraft/client/Minecraft"},
    {"field_72307_f", "", "f_94083482", "net/minecraft/unmapped/C_24654288"},
    {"field_72308_g", "", "f_38514196", "net/minecraft/unmapped/C_24654288"},
    {"field_72313_a", "", "f_92820457", "net/minecraft/unmapped/C_24654288"},
    {"field_72334_f", "", "f_24562106", "net/minecraft/unmapped/C_82690114"},
    {"field_72336_d", "", "f_89130367", "net/minecraft/unmapped/C_82690114"},
    {"field_72337_e", "", "f_98553650", "net/minecraft/unmapped/C_82690114"},
    {"field_72338_b", "", "f_80314167", "net/minecraft/unmapped/C_82690114"},
    {"field_72339_c", "", "f_85940458", "net/minecraft/unmapped/C_82690114"},
    {"field_72340_a", "", "f_87518512", "net/minecraft/unmapped/C_82690114"},
    {"field_72448_b", "", "f_95060918", "net/minecraft/unmapped/C_94584382"},
    {"field_72449_c", "", "f_88390642", "net/minecraft/unmapped/C_94584382"},
    {"field_72450_a", "", "f_96140729", "net/minecraft/unmapped/C_94584382"},
    {"field_72596_d", "", "f_88511549", "net/minecraft/unmapped/C_47272505$C_99567254"},
    {"field_72738_E", "", "f_79069085", "net/minecraft/unmapped/C_24384787"},
    {"field_72996_f", "", "f_97717459", "net/minecraft/unmapped/C_64041439"},
    {"field_73010_i", "", "f_51003174", "net/minecraft/unmapped/C_64041439"},
    {"field_73112_e", "", "f_78720466", "net/minecraft/unmapped/C_58838815"},
    {"field_73115_a", "", "f_62634985", "net/minecraft/unmapped/C_58838815"},
    {"field_73838_g", "", "f_67587688", "net/minecraft/unmapped/C_97866173"},
    {"field_73845_h", "", "f_86854635", "net/minecraft/unmapped/C_97866173"},
    {"field_74279_e", "", "f_15357361", "net/minecraft/unmapped/C_82837181"},
    {"field_74281_c", "", "f_09102819", "net/minecraft/unmapped/C_82837181"},
    {"field_74311_E", "", "f_89071996", "net/minecraft/unmapped/C_76792751"},
    {"field_74312_F", "", "f_16700522", "net/minecraft/unmapped/C_76792751"},
    {"field_74313_G", "", "f_49149367", "net/minecraft/unmapped/C_76792751"},
    {"field_74314_A", "", "f_94470987", "net/minecraft/unmapped/C_76792751"},
    {"field_74334_X", "", "f_24379561", "net/minecraft/unmapped/C_76792751"},
    {"field_74341_c", "", "f_92231362", "net/minecraft/unmapped/C_76792751"},
    {"field_74512_d", "", "f_57264828", "net/minecraft/unmapped/C_23708450"},
    {"field_74513_e", "", "f_12238520", "net/minecraft/unmapped/C_23708450"},
    {"field_74541_b", "", "f_61128233", "net/minecraft/unmapped/C_46155730"},
    {"field_75151_b", "", "f_84566804", "net/minecraft/unmapped/C_46053237"},
    {"field_75152_c", "", "f_66294390", "net/minecraft/unmapped/C_46053237"},
    {"field_75221_f", "", "f_40293340", "net/minecraft/unmapped/C_12356698"},
    {"field_75222_d", "", "f_00184299", "net/minecraft/unmapped/C_12356698"},
    {"field_75223_e", "", "f_95205544", "net/minecraft/unmapped/C_12356698"},
    {"field_75866_b", "", "f_84765593", "net/minecraft/unmapped/C_48441102"},
    {"field_76001_A", "", "f_74815708", "net/minecraft/unmapped/C_95236836"},
    {"field_76440_q", "", "f_80991810", "net/minecraft/unmapped/C_26934808"},
    {"field_77991_e", "", "f_28304574", "net/minecraft/unmapped/C_88708284"},
    {"field_77994_a", "", "f_60602012", "net/minecraft/unmapped/C_88708284"},
    {"field_78528_u", "", "f_53007848", "net/minecraft/unmapped/C_03140863"},
    {"field_78723_d", "", "f_85791452", "net/minecraft/unmapped/C_32232284"},
    {"field_78725_b", "", "f_68565178", "net/minecraft/unmapped/C_32232284"},
    {"field_78726_c", "", "f_74828668", "net/minecraft/unmapped/C_32232284"},
    {"field_78728_n", "", "f_51446732", "net/minecraft/unmapped/C_32232284"},
    {"field_78730_l", "", "f_38088493", "net/minecraft/unmapped/C_32232284"},
    {"field_78731_m", "", "f_85335818", "net/minecraft/unmapped/C_32232284"},
    {"field_78770_f", "", "f_65470646", "net/minecraft/unmapped/C_34267874"},
    {"field_78777_l", "", "f_08673889", "net/minecraft/unmapped/C_34267874"},
    {"field_78778_j", "", "f_02920086", "net/minecraft/unmapped/C_34267874"},
    {"fontRendererObj", "Lnet/minecraft/unmapped/C_23014920;", "f_11884601", "net/minecraft/unmapped/C_85740840"},
    {"fontRendererObj", "Lnet/minecraft/unmapped/C_23014920;", "f_21497584", "net/minecraft/client/Minecraft"},
    {"fovSetting", "", "f_24379561", "net/minecraft/unmapped/C_76792751"},
    {"fuse", "", "f_25392235", "net/minecraft/unmapped/C_09140510"},
    {"gameSettings", "Lnet/minecraft/unmapped/C_76792751;", "f_29295226", "net/minecraft/unmapped/C_08381405"},
    {"gameSettings", "Lnet/minecraft/unmapped/C_76792751;", "f_58088711", "net/minecraft/client/Minecraft"},
    {"gameSettings", "Lnet/minecraft/unmapped/C_76792751;", "f_95382009", "net/minecraft/unmapped/C_57103744"},
    {"guiLeft", "", "f_86721753", "net/minecraft/unmapped/C_87711245"},
    {"guiTop", "", "f_86953664", "net/minecraft/unmapped/C_87711245"},
    {"height", "I", "f_00173992", "net/minecraft/unmapped/C_85125467"},
    {"height", "I", "f_06406560", "net/minecraft/unmapped/C_10553137$C_63455388"},
    {"height", "I", "f_07021018", "net/minecraft/unmapped/C_85740840"},
    {"height", "I", "f_30184164", "net/minecraft/unmapped/C_16178213"},
    {"height", "I", "f_30558827", "net/minecraft/unmapped/C_92307791$C_89391134"},
    {"height", "I", "f_40739294", "net/minecraft/unmapped/C_68412326$C_87088537"},
    {"height", "I", "f_41056205", "net/minecraft/unmapped/C_76575783"},
    {"height", "I", "f_62314747", "net/minecraft/unmapped/C_66554568"},
    {"height", "I", "f_64542188", "net/minecraft/unmapped/C_15723796"},
    {"height", "I", "f_70150026", "net/minecraft/unmapped/C_28898744"},
    {"height", "I", "f_79100869", "net/minecraft/unmapped/C_74688326"},
    {"height", "I", "f_88236273", "net/minecraft/realms/RealmsScreen"},
    {"height", "I", "f_99170546", "net/minecraft/unmapped/C_68412326$C_53232530"},
    {"hitVec", "Lnet/minecraft/unmapped/C_94584382;", "f_10419901", "net/minecraft/unmapped/C_94816707"},
    {"hitVec", "Lnet/minecraft/unmapped/C_94584382;", "f_94083482", "net/minecraft/unmapped/C_24654288"},
    {"hurtTime", "", "f_51635995", "net/minecraft/unmapped/C_74425583"},
    {"ingameGUI", "", "f_28235293", "net/minecraft/client/Minecraft"},
    {"inputField", "", "f_48091600", "net/minecraft/unmapped/C_63704535"},
    {"inventory", "", "f_29439708", "net/minecraft/unmapped/C_40996800"},
    {"inventorySlots", "Ljava/util/List;", "f_84566804", "net/minecraft/unmapped/C_46053237"},
    {"inventorySlots", "Lnet/minecraft/unmapped/C_46053237;", "f_76651046", "net/minecraft/unmapped/C_87711245"},
    {"iron", "", "f_16486116", "net/minecraft/unmapped/C_89604096"},
    {"isHittingBlock", "", "f_02920086", "net/minecraft/unmapped/C_34267874"},
    {"itemDamage", "", "f_28304574", "net/minecraft/unmapped/C_88708284"},
    {"keyBindAttack", "", "f_16700522", "net/minecraft/unmapped/C_76792751"},
    {"keyBindJump", "", "f_94470987", "net/minecraft/unmapped/C_76792751"},
    {"keyBindSneak", "", "f_89071996", "net/minecraft/unmapped/C_76792751"},
    {"keyBindSprint", "", "f_50204069", "net/minecraft/unmapped/C_76792751"},
    {"keyBindUseItem", "", "f_49149367", "net/minecraft/unmapped/C_76792751"},
    {"keyCode", "", "f_57264828", "net/minecraft/unmapped/C_23708450"},
    {"lastTickPosX", "", "f_09368719", "net/minecraft/unmapped/C_42232651"},
    {"lastTickPosY", "", "f_93723721", "net/minecraft/unmapped/C_42232651"},
    {"lastTickPosZ", "", "f_84066837", "net/minecraft/unmapped/C_42232651"},
    {"left", "", "f_75523779", "net/minecraft/unmapped/C_76575783"},
    {"leftClickCounter", "", "f_12143847", "net/minecraft/client/Minecraft"},
    {"lineString", "", "f_61128233", "net/minecraft/unmapped/C_46155730"},
    {"loadedEntityList", "", "f_97717459", "net/minecraft/unmapped/C_64041439"},
    {"loadedTileEntityList", "", "f_26916838", "net/minecraft/unmapped/C_64041439"},
    {"mainInventory", "", "f_35249023", "net/minecraft/unmapped/C_87542771"},
    {"maxX", "D", "f_38964709", "net/minecraft/unmapped/C_81592558"},
    {"maxX", "D", "f_89130367", "net/minecraft/unmapped/C_82690114"},
    {"maxY", "D", "f_93913410", "net/minecraft/unmapped/C_81592558"},
    {"maxY", "D", "f_98553650", "net/minecraft/unmapped/C_82690114"},
    {"maxZ", "D", "f_01628275", "net/minecraft/unmapped/C_81592558"},
    {"maxZ", "D", "f_24562106", "net/minecraft/unmapped/C_82690114"},
    {"minX", "D", "f_74837862", "net/minecraft/unmapped/C_81592558"},
    {"minX", "D", "f_87518512", "net/minecraft/unmapped/C_82690114"},
    {"minY", "D", "f_00542268", "net/minecraft/unmapped/C_81592558"},
    {"minY", "D", "f_80314167", "net/minecraft/unmapped/C_82690114"},
    {"minZ", "D", "f_37253879", "net/minecraft/unmapped/C_81592558"},
    {"minZ", "D", "f_85940458", "net/minecraft/unmapped/C_82690114"},
    {"miningPlayerEntId", "", "f_62634985", "net/minecraft/unmapped/C_58838815"},
    {"motionX", "", "f_24826402", "net/minecraft/unmapped/C_42232651"},
    {"motionY", "", "f_35148123", "net/minecraft/unmapped/C_42232651"},
    {"motionZ", "D", "f_21201587", "net/minecraft/unmapped/C_42232651"},
    {"motionZ", "D", "f_89068833", "net/minecraft/unmapped/C_77505663"},
    {"mouseSensitivity", "", "f_92231362", "net/minecraft/unmapped/C_76792751"},
    {"name", "Ljava/lang/String;", "f_00297952", "net/minecraft/unmapped/C_28786548$C_08529626"},
    {"name", "Ljava/lang/String;", "f_08104412", "net/minecraft/unmapped/C_96444008$C_74313310"},
    {"name", "Ljava/lang/String;", "f_11036684", "net/minecraft/unmapped/C_25664286$C_59426336"},
    {"name", "Ljava/lang/String;", "f_11583169", "net/minecraft/unmapped/C_21479319$C_05384416"},
    {"name", "Ljava/lang/String;", "f_13953063", "net/minecraft/unmapped/C_62864401"},
    {"name", "Ljava/lang/String;", "f_14044850", "net/minecraft/unmapped/C_02333628$C_21994671"},
    {"name", "Ljava/lang/String;", "f_14601547", "net/minecraft/unmapped/C_55476890"},
    {"name", "Ljava/lang/String;", "f_16339084", "net/minecraft/unmapped/C_68680121$C_67317087"},
    {"name", "Ljava/lang/String;", "f_16853632", "net/minecraft/unmapped/C_98399068"},
    {"name", "Ljava/lang/String;", "f_17267923", "net/minecraft/unmapped/C_39151940$C_38410457"},
    {"name", "Ljava/lang/String;", "f_21771911", "net/minecraft/unmapped/C_03839261$C_29522474"},
    {"name", "Ljava/lang/String;", "f_22969422", "net/minecraft/unmapped/C_23747458"},
    {"name", "Ljava/lang/String;", "f_24979365", "net/minecraft/unmapped/C_81168785$C_65713909"},
    {"name", "Ljava/lang/String;", "f_27586519", "net/minecraft/unmapped/C_69835601$C_91868603"},
    {"name", "Ljava/lang/String;", "f_28002577", "net/minecraft/unmapped/C_52791181"},
    {"name", "Ljava/lang/String;", "f_32581780", "net/minecraft/unmapped/C_95568557$C_36953765"},
    {"name", "Ljava/lang/String;", "f_32964218", "net/minecraft/unmapped/C_29334217$C_58918003"},
    {"name", "Ljava/lang/String;", "f_37188253", "net/minecraft/unmapped/C_11340426$C_57616641"},
    {"name", "Ljava/lang/String;", "f_42523508", "net/minecraft/unmapped/C_07874483$C_05906263"},
    {"name", "Ljava/lang/String;", "f_42618435", "net/minecraft/unmapped/C_44663923$C_95214339"},
    {"name", "Ljava/lang/String;", "f_42766625", "net/minecraft/unmapped/C_47681290$C_78736975"},
    {"name", "Ljava/lang/String;", "f_45774330", "net/minecraft/unmapped/C_24720596"},
    {"name", "Ljava/lang/String;", "f_46469603", "net/minecraft/unmapped/C_97987537$C_65447211"},
    {"name", "Ljava/lang/String;", "f_50603006", "net/minecraft/unmapped/C_11520433$C_95782144"},
    {"name", "Ljava/lang/String;", "f_50791677", "net/minecraft/unmapped/C_60248056$C_85190492"},
    {"name", "Ljava/lang/String;", "f_50977560", "net/minecraft/unmapped/C_72517745$C_16406913"},
    {"name", "Ljava/lang/String;", "f_51175179", "net/minecraft/unmapped/C_16346676$C_06478485"},
    {"name", "Ljava/lang/String;", "f_54799227", "net/minecraft/unmapped/C_75957563$C_68309369"},
    {"name", "Ljava/lang/String;", "f_54855468", "net/minecraft/unmapped/C_42856767$C_78442035"},
    {"name", "Ljava/lang/String;", "f_55705162", "net/minecraft/unmapped/C_28786548"},
    {"name", "Ljava/lang/String;", "f_57508434", "net/minecraft/unmapped/C_85460302"},
    {"name", "Ljava/lang/String;", "f_59940592", "net/minecraft/unmapped/C_30593188"},
    {"name", "Ljava/lang/String;", "f_62583861", "net/minecraft/unmapped/C_61522066"},
    {"name", "Ljava/lang/String;", "f_63809325", "net/minecraft/unmapped/C_72656699"},
    {"name", "Ljava/lang/String;", "f_64673605", "net/minecraft/unmapped/C_62524457$C_61024993"},
    {"name", "Ljava/lang/String;", "f_64732375", "net/minecraft/unmapped/C_51265047$C_25527418"},
    {"name", "Ljava/lang/String;", "f_65938743", "net/minecraft/unmapped/C_18072592"},
    {"name", "Ljava/lang/String;", "f_71344147", "net/minecraft/unmapped/C_13231860$C_68797768"},
    {"name", "Ljava/lang/String;", "f_74265417", "net/minecraft/unmapped/C_58157882$C_16326420"},
    {"name", "Ljava/lang/String;", "f_79127100", "net/minecraft/unmapped/C_06007608$C_36868821"},
    {"name", "Ljava/lang/String;", "f_80095493", "net/minecraft/unmapped/C_47002140"},
    {"name", "Ljava/lang/String;", "f_80319165", "net/minecraft/unmapped/C_26934808"},
    {"name", "Ljava/lang/String;", "f_82204570", "net/minecraft/unmapped/C_13231860$C_00718292"},
    {"name", "Ljava/lang/String;", "f_82577218", "net/minecraft/unmapped/C_65971603$C_46966919"},
    {"name", "Ljava/lang/String;", "f_82850496", "net/minecraft/unmapped/C_33141561$C_60704254"},
    {"name", "Ljava/lang/String;", "f_87313870", "net/minecraft/unmapped/C_21700931$C_17072658"},
    {"name", "Ljava/lang/String;", "f_90312985", "net/minecraft/unmapped/C_05062620"},
    {"name", "Ljava/lang/String;", "f_91305013", "net/minecraft/unmapped/C_49122968"},
    {"name", "Ljava/lang/String;", "f_97424752", "net/minecraft/unmapped/C_97645581$C_40495590"},
    {"name", "Ljava/lang/String;", "f_98616623", "net/minecraft/unmapped/C_68226429"},
    {"name", "Ljava/lang/String;", "f_99999766", "net/minecraft/unmapped/C_65583979$C_50682869"},
    {"objectMouseOver", "", "f_81460813", "net/minecraft/client/Minecraft"},
    {"onGround", "Z", "f_21335956", "net/minecraft/unmapped/C_20099658"},
    {"onGround", "Z", "f_38615715", "net/minecraft/unmapped/C_77505663"},
    {"onGround", "Z", "f_47825615", "net/minecraft/unmapped/C_42232651"},
    {"onGround", "Z", "f_85477293", "net/minecraft/unmapped/C_14614014"},
    {"onGround", "Z", "f_86989131", "net/minecraft/unmapped/C_48216712"},
    {"partialBlockProgress", "", "f_78720466", "net/minecraft/unmapped/C_58838815"},
    {"path", "", "f_84765593", "net/minecraft/unmapped/C_48441102"},
    {"pitch", "F", "f_01182615", "net/minecraft/unmapped/C_24866764"},
    {"pitch", "F", "f_15431460", "net/minecraft/unmapped/C_65971603$C_46966919"},
    {"pitch", "F", "f_72152582", "net/minecraft/unmapped/C_20099658"},
    {"pitch", "F", "f_79802412", "net/minecraft/unmapped/C_75661129"},
    {"playerController", "", "f_17639899", "net/minecraft/client/Minecraft"},
    {"playerEntities", "", "f_51003174", "net/minecraft/unmapped/C_64041439"},
    {"pointedEntity", "Lnet/minecraft/unmapped/C_42232651;", "f_30642501", "net/minecraft/client/Minecraft"},
    {"pointedEntity", "Lnet/minecraft/unmapped/C_42232651;", "f_37411277", "net/minecraft/unmapped/C_32232284"},
    {"pointedEntity", "Lnet/minecraft/unmapped/C_42232651;", "f_53007848", "net/minecraft/unmapped/C_03140863"},
    {"pos", "Lnet/minecraft/unmapped/C_32594356;", "f_06436585", "net/minecraft/unmapped/C_97680019"},
    {"pos", "Lnet/minecraft/unmapped/C_32594356;", "f_58360366", "net/minecraft/unmapped/C_48330021"},
    {"pos", "Lnet/minecraft/unmapped/C_32594356;", "f_60295035", "net/minecraft/unmapped/C_02333628$C_92241048"},
    {"pos", "Lnet/minecraft/unmapped/C_32594356;", "f_69360005", "net/minecraft/unmapped/C_21095918"},
    {"pos", "Lnet/minecraft/unmapped/C_32594356;", "f_71844426", "net/minecraft/unmapped/C_40735137"},
    {"pos", "Lnet/minecraft/unmapped/C_32594356;", "f_71958743", "net/minecraft/unmapped/C_67507395$C_70237234"},
    {"pos", "Lnet/minecraft/unmapped/C_32594356;", "f_74047124", "net/minecraft/unmapped/C_39000935$C_96911915"},
    {"pos", "Lnet/minecraft/unmapped/C_32594356;", "f_76349144", "net/minecraft/unmapped/C_64626110"},
    {"pos", "Lnet/minecraft/unmapped/C_32594356;", "f_97650835", "net/minecraft/unmapped/C_02033229$C_70763840"},
    {"posX", "D", "f_47628182", "net/minecraft/unmapped/C_86243658"},
    {"posX", "D", "f_53780942", "net/minecraft/unmapped/C_04411667"},
    {"posX", "D", "f_63269372", "net/minecraft/unmapped/C_35249531"},
    {"posX", "D", "f_78826675", "net/minecraft/unmapped/C_42232651"},
    {"posY", "D", "f_20219197", "net/minecraft/unmapped/C_35249531"},
    {"posY", "D", "f_31030949", "net/minecraft/unmapped/C_42232651"},
    {"posY", "D", "f_42753572", "net/minecraft/unmapped/C_86243658"},
    {"posY", "D", "f_72499918", "net/minecraft/unmapped/C_04411667"},
    {"posZ", "D", "f_25002285", "net/minecraft/unmapped/C_86243658"},
    {"posZ", "D", "f_29606711", "net/minecraft/unmapped/C_04411667"},
    {"posZ", "D", "f_76750506", "net/minecraft/unmapped/C_35249531"},
    {"posZ", "D", "f_97691941", "net/minecraft/unmapped/C_42232651"},
    {"potion", "", "f_74815708", "net/minecraft/unmapped/C_95236836"},
    {"pressed", "", "f_12238520", "net/minecraft/unmapped/C_23708450"},
    {"prevPosX", "", "f_59999765", "net/minecraft/unmapped/C_42232651"},
    {"prevPosY", "", "f_90348373", "net/minecraft/unmapped/C_42232651"},
    {"prevPosZ", "", "f_88346412", "net/minecraft/unmapped/C_42232651"},
    {"q", "", "f_55170129", "net/minecraft/unmapped/C_37925375$C_12714556"},
    {"record", "", "f_37889412", "net/minecraft/unmapped/C_88996113$C_89435341"},
    {"recordPlaying", "", "f_67587688", "net/minecraft/unmapped/C_97866173"},
    {"recordPlayingUpFor", "", "f_86854635", "net/minecraft/unmapped/C_97866173"},
    {"renderGlobal", "Lnet/minecraft/unmapped/C_24384787;", "f_19596727", "net/minecraft/unmapped/C_61390454"},
    {"renderGlobal", "Lnet/minecraft/unmapped/C_24384787;", "f_48619021", "net/minecraft/client/Minecraft"},
    {"renderGlobal", "Lnet/minecraft/unmapped/C_24384787;", "f_61747675", "net/minecraft/unmapped/C_68333747"},
    {"renderManager", "Lnet/minecraft/unmapped/C_32232284;", "f_25770364", "net/minecraft/client/Minecraft"},
    {"renderManager", "Lnet/minecraft/unmapped/C_32232284;", "f_35951631", "net/minecraft/unmapped/C_35412243"},
    {"renderManager", "Lnet/minecraft/unmapped/C_32232284;", "f_55826321", "net/minecraft/unmapped/C_24384787"},
    {"renderManager", "Lnet/minecraft/unmapped/C_32232284;", "f_93698334", "net/minecraft/unmapped/C_53593123"},
    {"renderPartialTicks", "", "f_09102819", "net/minecraft/unmapped/C_82837181"},
    {"renderPosX", "", "f_68565178", "net/minecraft/unmapped/C_32232284"},
    {"renderPosY", "", "f_74828668", "net/minecraft/unmapped/C_32232284"},
    {"renderPosZ", "", "f_85791452", "net/minecraft/unmapped/C_32232284"},
    {"renderViewEntity", "", "f_63700667", "net/minecraft/client/Minecraft"},
    {"renderYawOffset", "", "f_21972499", "net/minecraft/unmapped/C_74425583"},
    {"requestId", "", "f_88511549", "net/minecraft/unmapped/C_47272505$C_99567254"},
    {"ridingEntity", "", "f_03824457", "net/minecraft/unmapped/C_42232651"},
    {"right", "", "f_07002451", "net/minecraft/unmapped/C_76575783"},
    {"rightClickDelayTimer", "", "f_98934656", "net/minecraft/client/Minecraft"},
    {"rotating", "", "f_12764789", "net/minecraft/unmapped/C_20099658"},
    {"rotationPitch", "", "f_03549461", "net/minecraft/unmapped/C_42232651"},
    {"rotationYaw", "", "f_80130373", "net/minecraft/unmapped/C_42232651"},
    {"rotationYawHead", "", "f_50412996", "net/minecraft/unmapped/C_74425583"},
    {"selector", "", "f_13562634", "net/minecraft/unmapped/C_05872983"},
    {"session", "Lnet/minecraft/unmapped/C_87604186;", "f_69329575", "net/minecraft/client/Minecraft"},
    {"session", "Lnet/minecraft/unmapped/C_87604186;", "f_91391412", "net/minecraft/unmapped/C_10553137$C_60306591"},
    {"sharpness", "", "f_73649798", "net/minecraft/unmapped/C_24720596"},
    {"slotNumber", "", "f_00184299", "net/minecraft/unmapped/C_12356698"},
    {"stackSize", "", "f_60602012", "net/minecraft/unmapped/C_88708284"},
    {"stained_hardened_clay", "", "f_61414588", "net/minecraft/unmapped/C_53524147"},
    {"stone", "", "f_55862445", "net/minecraft/unmapped/C_53524147"},
    {"text", "Ljava/lang/String;", "f_05753563", "net/minecraft/unmapped/C_69136080"},
    {"text", "Ljava/lang/String;", "f_07858179", "net/minecraft/unmapped/C_16178213"},
    {"theMinecraft", "", "f_33079084", "net/minecraft/client/Minecraft"},
    {"thePlayer", "", "f_28396371", "net/minecraft/client/Minecraft"},
    {"theWorld", "Lnet/minecraft/unmapped/C_34399650;", "f_26407825", "net/minecraft/client/Minecraft"},
    {"theWorld", "Lnet/minecraft/unmapped/C_34399650;", "f_61719522", "net/minecraft/unmapped/C_24384787"},
    {"ticksExisted", "", "f_41909716", "net/minecraft/unmapped/C_42232651"},
    {"timer", "", "f_45385386", "net/minecraft/client/Minecraft"},
    {"typeOfHit", "", "f_92820457", "net/minecraft/unmapped/C_24654288"},
    {"viewerPosX", "", "f_38088493", "net/minecraft/unmapped/C_32232284"},
    {"viewerPosY", "", "f_85335818", "net/minecraft/unmapped/C_32232284"},
    {"viewerPosZ", "", "f_51446732", "net/minecraft/unmapped/C_32232284"},
    {"width", "I", "f_05230747", "net/minecraft/unmapped/C_85740840"},
    {"width", "I", "f_29123894", "net/minecraft/unmapped/C_68412326$C_53232530"},
    {"width", "I", "f_29474499", "net/minecraft/unmapped/C_15723796"},
    {"width", "I", "f_32805192", "net/minecraft/unmapped/C_76575783"},
    {"width", "I", "f_57472450", "net/minecraft/unmapped/C_10553137$C_63455388"},
    {"width", "I", "f_62552009", "net/minecraft/unmapped/C_74688326"},
    {"width", "I", "f_63065497", "net/minecraft/unmapped/C_16178213"},
    {"width", "I", "f_64784750", "net/minecraft/unmapped/C_85125467"},
    {"width", "I", "f_73900211", "net/minecraft/realms/RealmsScreen"},
    {"width", "I", "f_81613396", "net/minecraft/unmapped/C_66554568"},
    {"width", "I", "f_87889368", "net/minecraft/unmapped/C_68412326$C_87088537"},
    {"windowId", "I", "f_02223463", "net/minecraft/unmapped/C_75191757"},
    {"windowId", "I", "f_04304146", "net/minecraft/unmapped/C_77068734"},
    {"windowId", "I", "f_04984862", "net/minecraft/unmapped/C_84972798"},
    {"windowId", "I", "f_13160979", "net/minecraft/unmapped/C_37565076"},
    {"windowId", "I", "f_17086432", "net/minecraft/unmapped/C_43177000"},
    {"windowId", "I", "f_19761254", "net/minecraft/unmapped/C_31847740"},
    {"windowId", "I", "f_46606448", "net/minecraft/unmapped/C_78726810"},
    {"windowId", "I", "f_50584332", "net/minecraft/unmapped/C_27747732"},
    {"windowId", "I", "f_66294390", "net/minecraft/unmapped/C_46053237"},
    {"windowId", "I", "f_86567578", "net/minecraft/unmapped/C_07273679"},
    {"windowId", "I", "f_86643219", "net/minecraft/unmapped/C_88033048"},
    {"wood", "", "f_60980542", "net/minecraft/unmapped/C_89604096"},
    {"xCoord", "D", "f_74958196", "net/minecraft/unmapped/C_64070979"},
    {"xCoord", "D", "f_96140729", "net/minecraft/unmapped/C_94584382"},
    {"xDisplayPosition", "", "f_95205544", "net/minecraft/unmapped/C_12356698"},
    {"yCoord", "D", "f_95060918", "net/minecraft/unmapped/C_94584382"},
    {"yCoord", "D", "f_99083750", "net/minecraft/unmapped/C_64070979"},
    {"yDisplayPosition", "", "f_40293340", "net/minecraft/unmapped/C_12356698"},
    {"yaw", "F", "f_04590499", "net/minecraft/unmapped/C_24866764"},
    {"yaw", "F", "f_08199781", "net/minecraft/unmapped/C_20099658"},
    {"zCoord", "D", "f_30917173", "net/minecraft/unmapped/C_64070979"},
    {"zCoord", "D", "f_88390642", "net/minecraft/unmapped/C_94584382"},
};
static const std::size_t kFieldRowCount = 567;

// 464 methods: MCP human name or SRG id -> Calamus gen2 hash. An empty
// descriptor means the name resolves to the same hash whatever the descriptor;
// the owner is the class that declares it, empty when unrelated rows share one hash.
static const MemberRow kMethodRows[] = {
    {"addPlayerToTeam", "", "m_25588812", "net/minecraft/unmapped/C_73166169"},
    {"addToSendQueue", "", "m_43500316", "net/minecraft/unmapped/C_88014908"},
    {"attackTargetEntityWithCurrentItem", "", "m_09197368", "net/minecraft/unmapped/C_40996800"},
    {"canBeCollidedWith", "", "m_23617273", "net/minecraft/unmapped/C_42232651"},
    {"canEntityBeSeen", "", "m_52308176", "net/minecraft/unmapped/C_74425583"},
    {"clickBlock", "", "m_60676490", "net/minecraft/unmapped/C_34267874"},
    {"connect", "(Ljava/lang/String;I)V", "m_31930312", "net/minecraft/realms/RealmsConnect"},
    {"connect", "(Ljava/lang/String;I)V", "m_61185264", "net/minecraft/unmapped/C_43496149"},
    {"create", "(Lnet/minecraft/unmapped/C_22168528;F)Lnet/minecraft/unmapped/C_70106630;", "m_45291123", "net/minecraft/unmapped/C_70106630"},
    {"create", "(Lnet/minecraft/unmapped/C_22168528;F)Lnet/minecraft/unmapped/C_70106630;", "m_77889195", "net/minecraft/unmapped/C_70106630"},
    {"createTeam", "", "m_58841967", "net/minecraft/unmapped/C_73166169"},
    {"displayGuiScreen", "", "m_52715402", "net/minecraft/client/Minecraft"},
    {"drawDefaultBackground", "", "m_34695786", "net/minecraft/unmapped/C_85740840"},
    {"drawScreen", "(IIF)V", "m_60498464", "net/minecraft/unmapped/C_76575783"},
    {"drawScreen", "(IIF)V", "m_93956703", "net/minecraft/unmapped/C_85740840"},
    {"extendedReach", "", "m_13345205", "net/minecraft/unmapped/C_34267874"},
    {"func_100015_a", "()Z", "m_70603120", "net/minecraft/unmapped/C_23708450"},
    {"func_110139_bj", "", "m_25185826", "net/minecraft/unmapped/C_74425583"},
    {"func_110143_aJ", "", "m_09697920", "net/minecraft/unmapped/C_74425583"},
    {"func_110143_aJ", "", "m_09697920", "net/minecraft/unmapped/C_80160488"},
    {"func_110143_aJ", "()F", "m_09697920", "net/minecraft/unmapped/C_74425583"},
    {"func_110143_aJ", "()F", "m_09697920", "net/minecraft/unmapped/C_80160488"},
    {"func_110143_aJ", "()F", "m_42302586", "net/minecraft/unmapped/C_65195890"},
    {"func_110432_I", "", "m_69521290", "net/minecraft/client/Minecraft"},
    {"func_111166_b", "()Ljava/lang/String;", "m_00635025", "net/minecraft/unmapped/C_05062620"},
    {"func_111166_b", "()Ljava/lang/String;", "m_01728675", "net/minecraft/unmapped/C_47002140"},
    {"func_111166_b", "()Ljava/lang/String;", "m_03262234", "net/minecraft/unmapped/C_21479319$C_05384416"},
    {"func_111166_b", "()Ljava/lang/String;", "m_07761077", "net/minecraft/unmapped/C_98861173"},
    {"func_111166_b", "()Ljava/lang/String;", "m_07787966", "net/minecraft/realms/Realms"},
    {"func_111166_b", "()Ljava/lang/String;", "m_14916878", "net/minecraft/unmapped/C_26934808"},
    {"func_111166_b", "()Ljava/lang/String;", "m_15649521", "net/minecraft/unmapped/C_11520433$C_95782144"},
    {"func_111166_b", "()Ljava/lang/String;", "m_15913398", "net/minecraft/unmapped/C_85460302"},
    {"func_111166_b", "()Ljava/lang/String;", "m_22168822", "net/minecraft/unmapped/C_35946071"},
    {"func_111166_b", "()Ljava/lang/String;", "m_24322822", "net/minecraft/unmapped/C_97645581$C_40495590"},
    {"func_111166_b", "()Ljava/lang/String;", "m_27822537", "net/minecraft/unmapped/C_24720596"},
    {"func_111166_b", "()Ljava/lang/String;", "m_50212521", "net/minecraft/unmapped/C_14483856"},
    {"func_111166_b", "()Ljava/lang/String;", "m_51006294", "net/minecraft/unmapped/C_06007608$C_36868821"},
    {"func_111166_b", "()Ljava/lang/String;", "m_53291365", "net/minecraft/unmapped/C_30593188"},
    {"func_111166_b", "()Ljava/lang/String;", "m_55225719", "net/minecraft/realms/RealmsAnvilLevelStorageSource"},
    {"func_111166_b", "()Ljava/lang/String;", "m_64430168", "net/minecraft/unmapped/C_66561723"},
    {"func_111166_b", "()Ljava/lang/String;", "m_98997855", "net/minecraft/unmapped/C_23078083"},
    {"func_111166_b", "()Ljava/lang/String;", "m_98997855", "net/minecraft/unmapped/C_58546627"},
    {"func_111285_a", "", "m_46001946", "net/minecraft/unmapped/C_87604186"},
    {"func_130002_c", "", "m_18370723", "net/minecraft/unmapped/C_42232651"},
    {"func_142014_c", "", "m_49692479", "net/minecraft/unmapped/C_74425583"},
    {"func_145748_c_", "", "m_33641726", "net/minecraft/unmapped/C_23078083"},
    {"func_145748_c_", "", "m_33641726", "net/minecraft/unmapped/C_58546627"},
    {"func_145748_c_", "", "m_33641726", "net/minecraft/unmapped/C_80160488"},
    {"func_145748_c_", "", "m_33641726", "net/minecraft/unmapped/C_87535732"},
    {"func_145748_c_", "()Ljava/lang/String;", "m_33380262", "net/minecraft/unmapped/C_88708284"},
    {"func_145748_c_", "()Ljava/lang/String;", "m_42112106", "net/minecraft/unmapped/C_30593188"},
    {"func_145748_c_", "()Ljava/lang/String;", "m_45657223", "net/minecraft/unmapped/C_28271920$C_83569783"},
    {"func_145748_c_", "()Ljava/lang/String;", "m_59791697", "net/minecraft/unmapped/C_87007645"},
    {"func_145748_c_", "()Ljava/lang/String;", "m_74420686", "net/minecraft/unmapped/C_28271920$C_78249581"},
    {"func_145748_c_", "()Ljava/lang/String;", "m_79977645", "net/minecraft/unmapped/C_05062620"},
    {"func_145748_c_", "()Lnet/minecraft/unmapped/C_95231345;", "m_33641726", "net/minecraft/unmapped/C_23078083"},
    {"func_145748_c_", "()Lnet/minecraft/unmapped/C_95231345;", "m_33641726", "net/minecraft/unmapped/C_58546627"},
    {"func_145748_c_", "()Lnet/minecraft/unmapped/C_95231345;", "m_33641726", "net/minecraft/unmapped/C_80160488"},
    {"func_145748_c_", "()Lnet/minecraft/unmapped/C_95231345;", "m_33641726", "net/minecraft/unmapped/C_87535732"},
    {"func_145748_c_", "()Lnet/minecraft/unmapped/C_95231345;", "m_47943542", "net/minecraft/unmapped/C_70759607$C_05019996"},
    {"func_145748_c_", "()Lnet/minecraft/unmapped/C_95231345;", "m_93267006", "net/minecraft/unmapped/C_97147141"},
    {"func_145782_y", "", "m_27036738", "net/minecraft/unmapped/C_42232651"},
    {"func_145782_y", "()I", "m_03272268", "net/minecraft/unmapped/C_37565076"},
    {"func_145782_y", "()I", "m_15683224", "net/minecraft/unmapped/C_42699272"},
    {"func_145782_y", "()I", "m_27036738", "net/minecraft/unmapped/C_42232651"},
    {"func_145782_y", "()I", "m_32199727", "net/minecraft/unmapped/C_89634238"},
    {"func_145782_y", "()I", "m_36732517", "net/minecraft/unmapped/C_37334942"},
    {"func_145782_y", "()I", "m_55292927", "net/minecraft/unmapped/C_14614014"},
    {"func_145782_y", "()I", "m_84474855", "net/minecraft/unmapped/C_47909326"},
    {"func_145782_y", "()I", "m_97023265", "net/minecraft/unmapped/C_28545193"},
    {"func_145782_y", "()I", "m_99921793", "net/minecraft/unmapped/C_26792765"},
    {"func_146023_a", "(Lnet/minecraft/unmapped/C_81592558;)F", "m_37796960", "net/minecraft/unmapped/C_88708284"},
    {"func_146023_a", "(Lnet/minecraft/unmapped/C_81592558;)F", "m_51990427", "net/minecraft/unmapped/C_87542771"},
    {"func_146103_bH", "", "m_37763343", "net/minecraft/unmapped/C_40996800"},
    {"func_146103_bH", "()Lcom/mojang/authlib/GameProfile;", "m_15269411", "net/minecraft/unmapped/C_97147141"},
    {"func_146103_bH", "()Lcom/mojang/authlib/GameProfile;", "m_37763343", "net/minecraft/unmapped/C_40996800"},
    {"func_146103_bH", "()Lcom/mojang/authlib/GameProfile;", "m_44551298", "net/minecraft/unmapped/C_88014908"},
    {"func_146103_bH", "()Lcom/mojang/authlib/GameProfile;", "m_76466819", "net/minecraft/unmapped/C_09211509$C_63363474"},
    {"func_146158_b", "", "m_20387035", "net/minecraft/unmapped/C_97866173"},
    {"func_146276_q_", "", "m_34695786", "net/minecraft/unmapped/C_85740840"},
    {"func_146367_a", "(Ljava/lang/String;I)V", "m_31930312", "net/minecraft/realms/RealmsConnect"},
    {"func_146367_a", "(Ljava/lang/String;I)V", "m_61185264", "net/minecraft/unmapped/C_43496149"},
    {"func_147104_D", "", "m_73689431", "net/minecraft/client/Minecraft"},
    {"func_147108_a", "", "m_52715402", "net/minecraft/client/Minecraft"},
    {"func_147114_u", "", "m_55181026", "net/minecraft/client/Minecraft"},
    {"func_147118_V", "", "m_08508000", "net/minecraft/client/Minecraft"},
    {"func_147183_a", "(Ljava/lang/String;)Lnet/minecraft/unmapped/C_97595263;", "m_04480891", "net/minecraft/unmapped/C_03735476"},
    {"func_147183_a", "(Ljava/lang/String;)Lnet/minecraft/unmapped/C_97595263;", "m_65173612", "net/minecraft/unmapped/C_73166169"},
    {"func_147192_d", "()Lnet/minecraft/unmapped/C_73166169;", "m_41012787", "net/minecraft/unmapped/C_30593188"},
    {"func_147192_d", "()Lnet/minecraft/unmapped/C_73166169;", "m_63054104", "net/minecraft/unmapped/C_64041439"},
    {"func_147192_d", "()Lnet/minecraft/unmapped/C_73166169;", "m_68112212", "net/minecraft/unmapped/C_03735476"},
    {"func_147194_f", "(Lnet/minecraft/unmapped/C_97595263;)V", "m_18544454", "net/minecraft/unmapped/C_73166169"},
    {"func_147297_a", "", "m_43500316", "net/minecraft/unmapped/C_88014908"},
    {"func_147673_a", "", "m_77889195", "net/minecraft/unmapped/C_70106630"},
    {"func_147673_a", "(Lnet/minecraft/unmapped/C_22168528;F)Lnet/minecraft/unmapped/C_70106630;", "m_45291123", "net/minecraft/unmapped/C_70106630"},
    {"func_147673_a", "(Lnet/minecraft/unmapped/C_22168528;F)Lnet/minecraft/unmapped/C_70106630;", "m_77889195", "net/minecraft/unmapped/C_70106630"},
    {"func_147682_a", "", "m_76360080", "net/minecraft/unmapped/C_95503740"},
    {"func_147682_a", "(Lnet/minecraft/unmapped/C_53396390;)V", "m_38883552", "net/minecraft/unmapped/C_03111506"},
    {"func_147682_a", "(Lnet/minecraft/unmapped/C_53396390;)V", "m_76360080", "net/minecraft/unmapped/C_95503740"},
    {"func_148128_a", "(IIF)V", "m_60498464", "net/minecraft/unmapped/C_76575783"},
    {"func_148128_a", "(IIF)V", "m_93956703", "net/minecraft/unmapped/C_85740840"},
    {"func_148254_d", "", "m_50076801", "net/minecraft/unmapped/C_87604186"},
    {"func_148255_b", "", "m_27174212", "net/minecraft/unmapped/C_87604186"},
    {"func_148747_b", "(III)Lnet/minecraft/unmapped/C_15815210;", "m_37951978", "net/minecraft/unmapped/C_56057114"},
    {"func_148928_d", "()I", "m_33798966", "net/minecraft/unmapped/C_18608044"},
    {"func_148928_d", "()I", "m_45112618", "net/minecraft/unmapped/C_78776045"},
    {"func_148928_d", "()I", "m_61282253", "net/minecraft/unmapped/C_03408293"},
    {"func_148928_d", "()I", "m_62825721", "net/minecraft/unmapped/C_93816630"},
    {"func_148928_d", "()I", "m_68087715", "net/minecraft/unmapped/C_75007057"},
    {"func_148928_d", "()I", "m_93455211", "net/minecraft/unmapped/C_14614014"},
    {"func_148932_c", "()I", "m_01683200", "net/minecraft/unmapped/C_03408293"},
    {"func_148932_c", "()I", "m_26273015", "net/minecraft/unmapped/C_75007057"},
    {"func_148932_c", "()I", "m_32364273", "net/minecraft/unmapped/C_93816630"},
    {"func_148932_c", "()I", "m_60217142", "net/minecraft/unmapped/C_18608044"},
    {"func_148932_c", "()I", "m_71604511", "net/minecraft/unmapped/C_14614014"},
    {"func_148932_c", "()I", "m_98966439", "net/minecraft/unmapped/C_78776045"},
    {"func_148933_e", "()I", "m_03604812", "net/minecraft/unmapped/C_14614014"},
    {"func_148933_e", "()I", "m_04445377", "net/minecraft/unmapped/C_78776045"},
    {"func_148933_e", "()I", "m_23514936", "net/minecraft/unmapped/C_93816630"},
    {"func_148933_e", "()I", "m_36487727", "net/minecraft/unmapped/C_18608044"},
    {"func_148933_e", "()I", "m_65615415", "net/minecraft/unmapped/C_75007057"},
    {"func_148933_e", "()I", "m_92750704", "net/minecraft/unmapped/C_03408293"},
    {"func_149574_g", "()Lnet/minecraft/unmapped/C_88708284;", "m_52538235", "net/minecraft/unmapped/C_18902094"},
    {"func_149574_g", "()Lnet/minecraft/unmapped/C_88708284;", "m_67635350", "net/minecraft/unmapped/C_13347427"},
    {"func_149574_g", "()Lnet/minecraft/unmapped/C_88708284;", "m_96527510", "net/minecraft/unmapped/C_12356698"},
    {"func_149617_f", "()Z", "m_40164672", "net/minecraft/unmapped/C_42232651"},
    {"func_149617_f", "()Z", "m_85531768", "net/minecraft/unmapped/C_74445000"},
    {"func_149682_b", "", "m_63461719", "net/minecraft/unmapped/C_81592558"},
    {"func_149684_b", "", "m_58693857", "net/minecraft/unmapped/C_81592558"},
    {"func_149688_o", "", "m_80029306", "net/minecraft/unmapped/C_81592558"},
    {"func_149732_F", "", "m_72526337", "net/minecraft/unmapped/C_81592558"},
    {"func_149739_a", "()Ljava/lang/String;", "m_04924149", "net/minecraft/unmapped/C_72517745$C_16406913"},
    {"func_149739_a", "()Ljava/lang/String;", "m_07176177", "net/minecraft/unmapped/C_11340426$C_57616641"},
    {"func_149739_a", "()Ljava/lang/String;", "m_18008107", "net/minecraft/unmapped/C_44663923$C_95214339"},
    {"func_149739_a", "()Ljava/lang/String;", "m_26269783", "net/minecraft/unmapped/C_68680121$C_67317087"},
    {"func_149739_a", "()Ljava/lang/String;", "m_27822537", "net/minecraft/unmapped/C_98888256"},
    {"func_149739_a", "()Ljava/lang/String;", "m_28997576", "net/minecraft/unmapped/C_96444008$C_74313310"},
    {"func_149739_a", "()Ljava/lang/String;", "m_31108468", "net/minecraft/unmapped/C_97987537$C_65447211"},
    {"func_149739_a", "()Ljava/lang/String;", "m_37727056", "net/minecraft/unmapped/C_07874483$C_05906263"},
    {"func_149739_a", "()Ljava/lang/String;", "m_40203417", "net/minecraft/unmapped/C_29334217$C_58918003"},
    {"func_149739_a", "()Ljava/lang/String;", "m_44446722", "net/minecraft/unmapped/C_81592558"},
    {"func_149739_a", "()Ljava/lang/String;", "m_45678367", "net/minecraft/unmapped/C_62864401"},
    {"func_149739_a", "()Ljava/lang/String;", "m_48278500", "net/minecraft/unmapped/C_58157882$C_16326420"},
    {"func_149739_a", "()Ljava/lang/String;", "m_55207153", "net/minecraft/unmapped/C_25664286$C_59426336"},
    {"func_149739_a", "()Ljava/lang/String;", "m_68785654", "net/minecraft/unmapped/C_65583979$C_50682869"},
    {"func_149739_a", "()Ljava/lang/String;", "m_73121947", "net/minecraft/unmapped/C_95568557$C_36953765"},
    {"func_149739_a", "()Ljava/lang/String;", "m_83521817", "net/minecraft/unmapped/C_33141561$C_60704254"},
    {"func_149739_a", "()Ljava/lang/String;", "m_84455455", "net/minecraft/unmapped/C_42856767$C_78442035"},
    {"func_149739_a", "()Ljava/lang/String;", "m_88901994", "net/minecraft/unmapped/C_23162084$C_73411567"},
    {"func_149739_a", "()Ljava/lang/String;", "m_95373059", "net/minecraft/unmapped/C_88708284"},
    {"func_150253_a", "", "m_45452323", "net/minecraft/unmapped/C_95231345"},
    {"func_150260_c", "", "m_30058393", "net/minecraft/unmapped/C_95231345"},
    {"func_150891_b", "", "m_18004261", "net/minecraft/unmapped/C_98888256"},
    {"func_150931_i", "", "m_10362024", "net/minecraft/unmapped/C_64104387"},
    {"func_150931_i", "()F", "m_10362024", "net/minecraft/unmapped/C_64104387"},
    {"func_150931_i", "()F", "m_45371002", "net/minecraft/unmapped/C_98888256$C_74597326"},
    {"func_150997_a", "", "m_37796960", "net/minecraft/unmapped/C_88708284"},
    {"func_151222_d", "", "m_84637414", "net/minecraft/unmapped/C_67393525"},
    {"func_151337_f", "()Lnet/minecraft/unmapped/C_81592558;", "m_27330207", "net/minecraft/unmapped/C_06229646"},
    {"func_151337_f", "()Lnet/minecraft/unmapped/C_81592558;", "m_41942209", "net/minecraft/unmapped/C_71226614"},
    {"func_151337_f", "()Lnet/minecraft/unmapped/C_81592558;", "m_41958956", "net/minecraft/unmapped/C_15815210"},
    {"func_151337_f", "()Lnet/minecraft/unmapped/C_81592558;", "m_52646951", "net/minecraft/unmapped/C_17024244"},
    {"func_151337_f", "()Lnet/minecraft/unmapped/C_81592558;", "m_96251309", "net/minecraft/unmapped/C_71827890"},
    {"func_151392_a", "", "m_25588812", "net/minecraft/unmapped/C_73166169"},
    {"func_151463_i", "", "m_31350030", "net/minecraft/unmapped/C_23708450"},
    {"func_151470_d", "", "m_70603120", "net/minecraft/unmapped/C_23708450"},
    {"func_174813_aQ", "", "m_41837471", "net/minecraft/unmapped/C_42232651"},
    {"func_174822_a", "", "m_85711859", "net/minecraft/unmapped/C_42232651"},
    {"func_174824_e", "", "m_53162711", "net/minecraft/unmapped/C_42232651"},
    {"func_175042_a", "", "m_88764363", "net/minecraft/unmapped/C_84615110"},
    {"func_175102_a", "(Ljava/lang/String;)Lnet/minecraft/unmapped/C_97147141;", "m_86503790", "net/minecraft/unmapped/C_88014908"},
    {"func_175104_a", "", "m_86503790", "net/minecraft/unmapped/C_88014908"},
    {"func_175275_f", "(Ljava/lang/String;)V", "m_06756082", "net/minecraft/unmapped/C_85740840"},
    {"func_175275_f", "(Ljava/lang/String;)V", "m_83442988", "net/minecraft/unmapped/C_57778754"},
    {"func_175599_af", "", "m_84598725", "net/minecraft/client/Minecraft"},
    {"func_175606_aa", "", "m_67314413", "net/minecraft/client/Minecraft"},
    {"func_176194_O", "(Lnet/minecraft/unmapped/C_32594356;)Lnet/minecraft/unmapped/C_15815210;", "m_77852500", "net/minecraft/unmapped/C_46108969"},
    {"func_176194_O", "(Lnet/minecraft/unmapped/C_32594356;)Lnet/minecraft/unmapped/C_15815210;", "m_92925147", "net/minecraft/unmapped/C_14917579"},
    {"func_176509_j", "()Lnet/minecraft/unmapped/C_98888256;", "m_23235460", "net/minecraft/unmapped/C_88708284"},
    {"func_176509_j", "()Lnet/minecraft/unmapped/C_98888256;", "m_77168299", "net/minecraft/unmapped/C_23969718"},
    {"func_177230_c", "", "m_41958956", "net/minecraft/unmapped/C_15815210"},
    {"func_177485_a", "", "m_37951978", "net/minecraft/unmapped/C_56057114"},
    {"func_177952_p", "", "m_23514936", "net/minecraft/unmapped/C_93816630"},
    {"func_177956_o", "", "m_62825721", "net/minecraft/unmapped/C_93816630"},
    {"func_177958_n", "", "m_32364273", "net/minecraft/unmapped/C_93816630"},
    {"func_178770_i", "", "m_57369594", ""},
    {"func_178772_a", "", "m_09939469", "net/minecraft/unmapped/C_97595263"},
    {"func_178782_a", "", "m_76126067", "net/minecraft/unmapped/C_24654288"},
    {"func_178845_a", "", "m_15269411", "net/minecraft/unmapped/C_97147141"},
    {"func_178853_c", "", "m_77971615", "net/minecraft/unmapped/C_97147141"},
    {"func_179223_d", "", "m_96251309", "net/minecraft/unmapped/C_71827890"},
    {"func_179322_b", "", "m_90410866", "net/minecraft/unmapped/C_93653830"},
    {"func_180450_b", "", "m_28591838", "net/minecraft/unmapped/C_84615110"},
    {"func_180495_p", "", "m_77852500", "net/minecraft/unmapped/C_46108969"},
    {"func_180511_b", "", "m_60676490", "net/minecraft/unmapped/C_34267874"},
    {"func_180684_e", "", "m_54877337", "net/minecraft/unmapped/C_11176054"},
    {"func_180799_ab", "", "m_16897760", "net/minecraft/unmapped/C_42232651"},
    {"func_70005_c_", "", "m_98997855", ""},
    {"func_70031_b", "", "m_48388745", "net/minecraft/unmapped/C_42232651"},
    {"func_70051_ag", "", "m_27780286", "net/minecraft/unmapped/C_42232651"},
    {"func_70067_L", "", "m_23617273", "net/minecraft/unmapped/C_42232651"},
    {"func_70085_c", "", "m_80294462", "net/minecraft/unmapped/C_21461336"},
    {"func_70090_H", "", "m_26067036", "net/minecraft/unmapped/C_42232651"},
    {"func_70093_af", "", "m_40164672", "net/minecraft/unmapped/C_42232651"},
    {"func_70111_Y", "", "m_27118460", "net/minecraft/unmapped/C_42232651"},
    {"func_70301_a", "", "m_87969967", "net/minecraft/unmapped/C_43616774"},
    {"func_70430_l", "()I", "m_11629594", "net/minecraft/unmapped/C_87542771"},
    {"func_70430_l", "()I", "m_75145386", "net/minecraft/unmapped/C_74425583"},
    {"func_70448_g", "", "m_27760697", "net/minecraft/unmapped/C_87542771"},
    {"func_70644_a", "", "m_27258118", "net/minecraft/unmapped/C_74425583"},
    {"func_70658_aO", "", "m_75145386", "net/minecraft/unmapped/C_74425583"},
    {"func_70676_i", "", "m_95361306", "net/minecraft/unmapped/C_42232651"},
    {"func_70685_l", "", "m_52308176", "net/minecraft/unmapped/C_74425583"},
    {"func_70694_bm", "", "m_68650840", "net/minecraft/unmapped/C_74425583"},
    {"func_71008_a", "", "m_66233697", "net/minecraft/unmapped/C_40996800"},
    {"func_71034_by", "", "m_87971593", "net/minecraft/unmapped/C_40996800"},
    {"func_71038_i", "", "m_68509015", "net/minecraft/unmapped/C_74425583"},
    {"func_71039_bw", "", "m_14571956", "net/minecraft/unmapped/C_40996800"},
    {"func_71057_bx", "", "m_42839784", "net/minecraft/unmapped/C_40996800"},
    {"func_71059_n", "", "m_09197368", "net/minecraft/unmapped/C_40996800"},
    {"func_71061_d_", "", "m_77131355", "net/minecraft/unmapped/C_42232651"},
    {"func_71351_a", "", "m_23936764", "net/minecraft/client/Minecraft"},
    {"func_71400_g", "", "m_12353564", "net/minecraft/client/Minecraft"},
    {"func_71410_x", "", "m_20213497", "net/minecraft/client/Minecraft"},
    {"func_72839_b", "", "m_31939869", "net/minecraft/unmapped/C_64041439"},
    {"func_72964_e", "", "m_27928573", "net/minecraft/unmapped/C_64041439"},
    {"func_73045_a", "", "m_99124674", "net/minecraft/unmapped/C_64041439"},
    {"func_74510_a", "", "m_57566831", "net/minecraft/unmapped/C_23708450"},
    {"func_75211_c", "", "m_96527510", "net/minecraft/unmapped/C_12356698"},
    {"func_75216_d", "", "m_66326040", "net/minecraft/unmapped/C_12356698"},
    {"func_76220_a", "", "m_16301600", "net/minecraft/unmapped/C_89604096"},
    {"func_76456_a", "", "m_18765928", "net/minecraft/unmapped/C_30281404"},
    {"func_76587_i", "", "m_38475086", "net/minecraft/unmapped/C_14917579"},
    {"func_77506_a", "", "m_17657909", "net/minecraft/unmapped/C_47465897"},
    {"func_77658_a", "", "m_27822537", "net/minecraft/unmapped/C_98888256"},
    {"func_77832_l", "", "m_91904504", "net/minecraft/unmapped/C_92086655"},
    {"func_77834_f", "", "m_52577361", "net/minecraft/unmapped/C_92086655"},
    {"func_77952_i", "", "m_30227787", "net/minecraft/unmapped/C_88708284"},
    {"func_77960_j", "", "m_21098843", "net/minecraft/unmapped/C_88708284"},
    {"func_77973_b", "", "m_23235460", "net/minecraft/unmapped/C_88708284"},
    {"func_78473_a", "", "m_09175101", "net/minecraft/unmapped/C_03140863"},
    {"func_78749_i", "", "m_13345205", "net/minecraft/unmapped/C_34267874"},
    {"func_78750_j", "", "m_52287065", "net/minecraft/unmapped/C_34267874"},
    {"func_78753_a", "", "m_01117962", "net/minecraft/unmapped/C_34267874"},
    {"func_78757_d", "", "m_36718273", "net/minecraft/unmapped/C_34267874"},
    {"func_78758_h", "", "m_87073809", "net/minecraft/unmapped/C_34267874"},
    {"func_78762_g", "", "m_55852432", "net/minecraft/unmapped/C_34267874"},
    {"func_78765_e", "", "m_79752542", "net/minecraft/unmapped/C_34267874"},
    {"func_78767_c", "", "m_43278352", "net/minecraft/unmapped/C_34267874"},
    {"func_78769_a", "", "m_85917970", "net/minecraft/unmapped/C_34267874"},
    {"func_82170_o", "", "m_30631706", "net/minecraft/unmapped/C_74425583"},
    {"func_82833_r", "", "m_33380262", "net/minecraft/unmapped/C_88708284"},
    {"func_82837_s", "", "m_26072430", "net/minecraft/unmapped/C_88708284"},
    {"func_96123_co", "", "m_73078432", "net/minecraft/unmapped/C_40996800"},
    {"func_96441_U", "", "m_63054104", "net/minecraft/unmapped/C_64041439"},
    {"func_96508_e", "", "m_65173612", "net/minecraft/unmapped/C_73166169"},
    {"func_96509_i", "", "m_42132668", "net/minecraft/unmapped/C_73166169"},
    {"func_96511_d", "", "m_18544454", "net/minecraft/unmapped/C_73166169"},
    {"func_96524_g", "", "m_24765557", "net/minecraft/unmapped/C_73166169"},
    {"func_96527_f", "", "m_58841967", "net/minecraft/unmapped/C_73166169"},
    {"func_96661_b", "", "m_76154159", "net/minecraft/unmapped/C_72624737"},
    {"get", "", "m_37951978", "net/minecraft/unmapped/C_56057114"},
    {"getAbsorptionAmount", "", "m_25185826", "net/minecraft/unmapped/C_74425583"},
    {"getBlock", "()Lnet/minecraft/unmapped/C_81592558;", "m_27330207", "net/minecraft/unmapped/C_06229646"},
    {"getBlock", "()Lnet/minecraft/unmapped/C_81592558;", "m_41942209", "net/minecraft/unmapped/C_71226614"},
    {"getBlock", "()Lnet/minecraft/unmapped/C_81592558;", "m_41958956", "net/minecraft/unmapped/C_15815210"},
    {"getBlock", "()Lnet/minecraft/unmapped/C_81592558;", "m_52646951", "net/minecraft/unmapped/C_17024244"},
    {"getBlock", "()Lnet/minecraft/unmapped/C_81592558;", "m_96251309", "net/minecraft/unmapped/C_71827890"},
    {"getBlockFromName", "", "m_58693857", "net/minecraft/unmapped/C_81592558"},
    {"getBlockReachDistance", "", "m_36718273", "net/minecraft/unmapped/C_34267874"},
    {"getBlockState", "(Lnet/minecraft/unmapped/C_32594356;)Lnet/minecraft/unmapped/C_15815210;", "m_77852500", "net/minecraft/unmapped/C_46108969"},
    {"getBlockState", "(Lnet/minecraft/unmapped/C_32594356;)Lnet/minecraft/unmapped/C_15815210;", "m_92925147", "net/minecraft/unmapped/C_14917579"},
    {"getBlockStorageArray", "", "m_38475086", "net/minecraft/unmapped/C_14917579"},
    {"getChatGUI", "", "m_20387035", "net/minecraft/unmapped/C_97866173"},
    {"getChunkFromChunkCoords", "", "m_27928573", "net/minecraft/unmapped/C_64041439"},
    {"getCollisionBorderSize", "", "m_27118460", "net/minecraft/unmapped/C_42232651"},
    {"getCurrentItem", "", "m_27760697", "net/minecraft/unmapped/C_87542771"},
    {"getCurrentServerData", "", "m_73689431", "net/minecraft/client/Minecraft"},
    {"getDamageVsEntity", "()F", "m_10362024", "net/minecraft/unmapped/C_64104387"},
    {"getDamageVsEntity", "()F", "m_45371002", "net/minecraft/unmapped/C_98888256$C_74597326"},
    {"getDisplayName", "()Ljava/lang/String;", "m_33380262", "net/minecraft/unmapped/C_88708284"},
    {"getDisplayName", "()Ljava/lang/String;", "m_42112106", "net/minecraft/unmapped/C_30593188"},
    {"getDisplayName", "()Ljava/lang/String;", "m_45657223", "net/minecraft/unmapped/C_28271920$C_83569783"},
    {"getDisplayName", "()Ljava/lang/String;", "m_59791697", "net/minecraft/unmapped/C_87007645"},
    {"getDisplayName", "()Ljava/lang/String;", "m_74420686", "net/minecraft/unmapped/C_28271920$C_78249581"},
    {"getDisplayName", "()Ljava/lang/String;", "m_79977645", "net/minecraft/unmapped/C_05062620"},
    {"getDisplayName", "()Lnet/minecraft/unmapped/C_95231345;", "m_33641726", "net/minecraft/unmapped/C_23078083"},
    {"getDisplayName", "()Lnet/minecraft/unmapped/C_95231345;", "m_33641726", "net/minecraft/unmapped/C_58546627"},
    {"getDisplayName", "()Lnet/minecraft/unmapped/C_95231345;", "m_33641726", "net/minecraft/unmapped/C_80160488"},
    {"getDisplayName", "()Lnet/minecraft/unmapped/C_95231345;", "m_33641726", "net/minecraft/unmapped/C_87535732"},
    {"getDisplayName", "()Lnet/minecraft/unmapped/C_95231345;", "m_47943542", "net/minecraft/unmapped/C_70759607$C_05019996"},
    {"getDisplayName", "()Lnet/minecraft/unmapped/C_95231345;", "m_93267006", "net/minecraft/unmapped/C_97147141"},
    {"getEffects", "(Lnet/minecraft/unmapped/C_88708284;)Ljava/util/List;", "m_52577361", "net/minecraft/unmapped/C_92086655"},
    {"getEffects", "(Lnet/minecraft/unmapped/C_88708284;)Ljava/util/List;", "m_91904504", "net/minecraft/unmapped/C_92086655"},
    {"getEnchantmentLevel", "", "m_17657909", "net/minecraft/unmapped/C_47465897"},
    {"getEntitiesWithinAABBExcludingEntity", "", "m_31939869", "net/minecraft/unmapped/C_64041439"},
    {"getEntityBoundingBox", "", "m_41837471", "net/minecraft/unmapped/C_42232651"},
    {"getEntityByID", "", "m_99124674", "net/minecraft/unmapped/C_64041439"},
    {"getEntityId", "()I", "m_03272268", "net/minecraft/unmapped/C_37565076"},
    {"getEntityId", "()I", "m_15683224", "net/minecraft/unmapped/C_42699272"},
    {"getEntityId", "()I", "m_27036738", "net/minecraft/unmapped/C_42232651"},
    {"getEntityId", "()I", "m_32199727", "net/minecraft/unmapped/C_89634238"},
    {"getEntityId", "()I", "m_36732517", "net/minecraft/unmapped/C_37334942"},
    {"getEntityId", "()I", "m_55292927", "net/minecraft/unmapped/C_14614014"},
    {"getEntityId", "()I", "m_84474855", "net/minecraft/unmapped/C_47909326"},
    {"getEntityId", "()I", "m_97023265", "net/minecraft/unmapped/C_28545193"},
    {"getEntityId", "()I", "m_99921793", "net/minecraft/unmapped/C_26792765"},
    {"getGameProfile", "()Lcom/mojang/authlib/GameProfile;", "m_15269411", "net/minecraft/unmapped/C_97147141"},
    {"getGameProfile", "()Lcom/mojang/authlib/GameProfile;", "m_37763343", "net/minecraft/unmapped/C_40996800"},
    {"getGameProfile", "()Lcom/mojang/authlib/GameProfile;", "m_44551298", "net/minecraft/unmapped/C_88014908"},
    {"getGameProfile", "()Lcom/mojang/authlib/GameProfile;", "m_76466819", "net/minecraft/unmapped/C_09211509$C_63363474"},
    {"getHasStack", "", "m_66326040", "net/minecraft/unmapped/C_12356698"},
    {"getHealth", "()F", "m_09697920", "net/minecraft/unmapped/C_74425583"},
    {"getHealth", "()F", "m_09697920", "net/minecraft/unmapped/C_80160488"},
    {"getHealth", "()F", "m_42302586", "net/minecraft/unmapped/C_65195890"},
    {"getHeldItem", "", "m_68650840", "net/minecraft/unmapped/C_74425583"},
    {"getIdFromBlock", "", "m_63461719", "net/minecraft/unmapped/C_81592558"},
    {"getIdFromItem", "", "m_18004261", "net/minecraft/unmapped/C_98888256"},
    {"getItem", "()Lnet/minecraft/unmapped/C_98888256;", "m_23235460", "net/minecraft/unmapped/C_88708284"},
    {"getItem", "()Lnet/minecraft/unmapped/C_98888256;", "m_77168299", "net/minecraft/unmapped/C_23969718"},
    {"getItemDamage", "", "m_30227787", "net/minecraft/unmapped/C_88708284"},
    {"getItemInUseDuration", "", "m_42839784", "net/minecraft/unmapped/C_40996800"},
    {"getKeyCode", "", "m_31350030", "net/minecraft/unmapped/C_23708450"},
    {"getLocalizedName", "", "m_72526337", "net/minecraft/unmapped/C_81592558"},
    {"getLook", "", "m_95361306", "net/minecraft/unmapped/C_42232651"},
    {"getMaterial", "", "m_80029306", "net/minecraft/unmapped/C_81592558"},
    {"getMetadata", "", "m_21098843", "net/minecraft/unmapped/C_88708284"},
    {"getMinecraft", "", "m_20213497", "net/minecraft/client/Minecraft"},
    {"getMouseOver", "", "m_09175101", "net/minecraft/unmapped/C_03140863"},
    {"getName", "()Ljava/lang/String;", "m_00635025", "net/minecraft/unmapped/C_05062620"},
    {"getName", "()Ljava/lang/String;", "m_01728675", "net/minecraft/unmapped/C_47002140"},
    {"getName", "()Ljava/lang/String;", "m_03262234", "net/minecraft/unmapped/C_21479319$C_05384416"},
    {"getName", "()Ljava/lang/String;", "m_07761077", "net/minecraft/unmapped/C_98861173"},
    {"getName", "()Ljava/lang/String;", "m_07787966", "net/minecraft/realms/Realms"},
    {"getName", "()Ljava/lang/String;", "m_14916878", "net/minecraft/unmapped/C_26934808"},
    {"getName", "()Ljava/lang/String;", "m_15649521", "net/minecraft/unmapped/C_11520433$C_95782144"},
    {"getName", "()Ljava/lang/String;", "m_15913398", "net/minecraft/unmapped/C_85460302"},
    {"getName", "()Ljava/lang/String;", "m_22168822", "net/minecraft/unmapped/C_35946071"},
    {"getName", "()Ljava/lang/String;", "m_24322822", "net/minecraft/unmapped/C_97645581$C_40495590"},
    {"getName", "()Ljava/lang/String;", "m_27822537", "net/minecraft/unmapped/C_24720596"},
    {"getName", "()Ljava/lang/String;", "m_50212521", "net/minecraft/unmapped/C_14483856"},
    {"getName", "()Ljava/lang/String;", "m_51006294", "net/minecraft/unmapped/C_06007608$C_36868821"},
    {"getName", "()Ljava/lang/String;", "m_53291365", "net/minecraft/unmapped/C_30593188"},
    {"getName", "()Ljava/lang/String;", "m_55225719", "net/minecraft/realms/RealmsAnvilLevelStorageSource"},
    {"getName", "()Ljava/lang/String;", "m_64430168", "net/minecraft/unmapped/C_66561723"},
    {"getName", "()Ljava/lang/String;", "m_98997855", "net/minecraft/unmapped/C_23078083"},
    {"getName", "()Ljava/lang/String;", "m_98997855", "net/minecraft/unmapped/C_58546627"},
    {"getNameTagVisibility", "", "m_57369594", ""},
    {"getNetHandler", "", "m_55181026", "net/minecraft/client/Minecraft"},
    {"getPlayerID", "", "m_27174212", "net/minecraft/unmapped/C_87604186"},
    {"getPlayerInfo", "", "m_86503790", "net/minecraft/unmapped/C_88014908"},
    {"getPlayersTeam", "", "m_42132668", "net/minecraft/unmapped/C_73166169"},
    {"getPositionEyes", "", "m_53162711", "net/minecraft/unmapped/C_42232651"},
    {"getPotionID", "", "m_18765928", "net/minecraft/unmapped/C_30281404"},
    {"getRegisteredName", "", "m_76154159", "net/minecraft/unmapped/C_72624737"},
    {"getRenderItem", "", "m_84598725", "net/minecraft/client/Minecraft"},
    {"getRenderViewEntity", "", "m_67314413", "net/minecraft/client/Minecraft"},
    {"getResponseTime", "", "m_77971615", "net/minecraft/unmapped/C_97147141"},
    {"getScoreboard", "()Lnet/minecraft/unmapped/C_73166169;", "m_41012787", "net/minecraft/unmapped/C_30593188"},
    {"getScoreboard", "()Lnet/minecraft/unmapped/C_73166169;", "m_63054104", "net/minecraft/unmapped/C_64041439"},
    {"getScoreboard", "()Lnet/minecraft/unmapped/C_73166169;", "m_68112212", "net/minecraft/unmapped/C_03735476"},
    {"getSession", "", "m_69521290", "net/minecraft/client/Minecraft"},
    {"getSiblings", "", "m_45452323", "net/minecraft/unmapped/C_95231345"},
    {"getSoundHandler", "", "m_08508000", "net/minecraft/client/Minecraft"},
    {"getStack", "()Lnet/minecraft/unmapped/C_88708284;", "m_52538235", "net/minecraft/unmapped/C_18902094"},
    {"getStack", "()Lnet/minecraft/unmapped/C_88708284;", "m_67635350", "net/minecraft/unmapped/C_13347427"},
    {"getStack", "()Lnet/minecraft/unmapped/C_88708284;", "m_96527510", "net/minecraft/unmapped/C_12356698"},
    {"getStackInSlot", "", "m_87969967", "net/minecraft/unmapped/C_43616774"},
    {"getStrVsBlock", "(Lnet/minecraft/unmapped/C_81592558;)F", "m_37796960", "net/minecraft/unmapped/C_88708284"},
    {"getStrVsBlock", "(Lnet/minecraft/unmapped/C_81592558;)F", "m_51990427", "net/minecraft/unmapped/C_87542771"},
    {"getTeam", "(Ljava/lang/String;)Lnet/minecraft/unmapped/C_97595263;", "m_04480891", "net/minecraft/unmapped/C_03735476"},
    {"getTeam", "(Ljava/lang/String;)Lnet/minecraft/unmapped/C_97595263;", "m_65173612", "net/minecraft/unmapped/C_73166169"},
    {"getToken", "", "m_50076801", "net/minecraft/unmapped/C_87604186"},
    {"getTotalArmorValue", "()I", "m_11629594", "net/minecraft/unmapped/C_87542771"},
    {"getTotalArmorValue", "()I", "m_75145386", "net/minecraft/unmapped/C_74425583"},
    {"getUnformattedText", "", "m_30058393", "net/minecraft/unmapped/C_95231345"},
    {"getUnlocalizedName", "()Ljava/lang/String;", "m_04924149", "net/minecraft/unmapped/C_72517745$C_16406913"},
    {"getUnlocalizedName", "()Ljava/lang/String;", "m_07176177", "net/minecraft/unmapped/C_11340426$C_57616641"},
    {"getUnlocalizedName", "()Ljava/lang/String;", "m_18008107", "net/minecraft/unmapped/C_44663923$C_95214339"},
    {"getUnlocalizedName", "()Ljava/lang/String;", "m_26269783", "net/minecraft/unmapped/C_68680121$C_67317087"},
    {"getUnlocalizedName", "()Ljava/lang/String;", "m_27822537", "net/minecraft/unmapped/C_98888256"},
    {"getUnlocalizedName", "()Ljava/lang/String;", "m_28997576", "net/minecraft/unmapped/C_96444008$C_74313310"},
    {"getUnlocalizedName", "()Ljava/lang/String;", "m_31108468", "net/minecraft/unmapped/C_97987537$C_65447211"},
    {"getUnlocalizedName", "()Ljava/lang/String;", "m_37727056", "net/minecraft/unmapped/C_07874483$C_05906263"},
    {"getUnlocalizedName", "()Ljava/lang/String;", "m_40203417", "net/minecraft/unmapped/C_29334217$C_58918003"},
    {"getUnlocalizedName", "()Ljava/lang/String;", "m_44446722", "net/minecraft/unmapped/C_81592558"},
    {"getUnlocalizedName", "()Ljava/lang/String;", "m_45678367", "net/minecraft/unmapped/C_62864401"},
    {"getUnlocalizedName", "()Ljava/lang/String;", "m_48278500", "net/minecraft/unmapped/C_58157882$C_16326420"},
    {"getUnlocalizedName", "()Ljava/lang/String;", "m_55207153", "net/minecraft/unmapped/C_25664286$C_59426336"},
    {"getUnlocalizedName", "()Ljava/lang/String;", "m_68785654", "net/minecraft/unmapped/C_65583979$C_50682869"},
    {"getUnlocalizedName", "()Ljava/lang/String;", "m_73121947", "net/minecraft/unmapped/C_95568557$C_36953765"},
    {"getUnlocalizedName", "()Ljava/lang/String;", "m_83521817", "net/minecraft/unmapped/C_33141561$C_60704254"},
    {"getUnlocalizedName", "()Ljava/lang/String;", "m_84455455", "net/minecraft/unmapped/C_42856767$C_78442035"},
    {"getUnlocalizedName", "()Ljava/lang/String;", "m_88901994", "net/minecraft/unmapped/C_23162084$C_73411567"},
    {"getUnlocalizedName", "()Ljava/lang/String;", "m_95373059", "net/minecraft/unmapped/C_88708284"},
    {"getUsername", "", "m_46001946", "net/minecraft/unmapped/C_87604186"},
    {"getWorldScoreboard", "", "m_73078432", "net/minecraft/unmapped/C_40996800"},
    {"getX", "()I", "m_01683200", "net/minecraft/unmapped/C_03408293"},
    {"getX", "()I", "m_26273015", "net/minecraft/unmapped/C_75007057"},
    {"getX", "()I", "m_32364273", "net/minecraft/unmapped/C_93816630"},
    {"getX", "()I", "m_60217142", "net/minecraft/unmapped/C_18608044"},
    {"getX", "()I", "m_71604511", "net/minecraft/unmapped/C_14614014"},
    {"getX", "()I", "m_98966439", "net/minecraft/unmapped/C_78776045"},
    {"getY", "()I", "m_33798966", "net/minecraft/unmapped/C_18608044"},
    {"getY", "()I", "m_45112618", "net/minecraft/unmapped/C_78776045"},
    {"getY", "()I", "m_61282253", "net/minecraft/unmapped/C_03408293"},
    {"getY", "()I", "m_62825721", "net/minecraft/unmapped/C_93816630"},
    {"getY", "()I", "m_68087715", "net/minecraft/unmapped/C_75007057"},
    {"getY", "()I", "m_93455211", "net/minecraft/unmapped/C_14614014"},
    {"getZ", "()I", "m_03604812", "net/minecraft/unmapped/C_14614014"},
    {"getZ", "()I", "m_04445377", "net/minecraft/unmapped/C_78776045"},
    {"getZ", "()I", "m_23514936", "net/minecraft/unmapped/C_93816630"},
    {"getZ", "()I", "m_36487727", "net/minecraft/unmapped/C_18608044"},
    {"getZ", "()I", "m_65615415", "net/minecraft/unmapped/C_75007057"},
    {"getZ", "()I", "m_92750704", "net/minecraft/unmapped/C_03408293"},
    {"hasDisplayName", "", "m_26072430", "net/minecraft/unmapped/C_88708284"},
    {"height", "", "m_05444328", "net/minecraft/realms/RealmsScreen"},
    {"instance", "", "m_49255699", "net/minecraft/unmapped/C_13858042"},
    {"interact", "", "m_80294462", "net/minecraft/unmapped/C_21461336"},
    {"interactFirst", "", "m_18370723", "net/minecraft/unmapped/C_42232651"},
    {"isInCreativeMode", "", "m_87073809", "net/minecraft/unmapped/C_34267874"},
    {"isInLava", "", "m_16897760", "net/minecraft/unmapped/C_42232651"},
    {"isInWater", "", "m_26067036", "net/minecraft/unmapped/C_42232651"},
    {"isKeyDown", "", "m_70603120", "net/minecraft/unmapped/C_23708450"},
    {"isNotCreative", "", "m_55852432", "net/minecraft/unmapped/C_34267874"},
    {"isOnSameTeam", "", "m_49692479", "net/minecraft/unmapped/C_74425583"},
    {"isPotionActive", "", "m_27258118", "net/minecraft/unmapped/C_74425583"},
    {"isSneaking", "()Z", "m_40164672", "net/minecraft/unmapped/C_42232651"},
    {"isSneaking", "()Z", "m_85531768", "net/minecraft/unmapped/C_74445000"},
    {"isSolid", "", "m_16301600", "net/minecraft/unmapped/C_89604096"},
    {"isSprinting", "", "m_27780286", "net/minecraft/unmapped/C_42232651"},
    {"isUsingItem", "", "m_14571956", "net/minecraft/unmapped/C_40996800"},
    {"maxX", "", "m_74577425", "net/minecraft/unmapped/C_28680650"},
    {"maxZ", "", "m_97514039", "net/minecraft/unmapped/C_28680650"},
    {"minX", "", "m_73344432", "net/minecraft/unmapped/C_28680650"},
    {"minZ", "", "m_74339605", "net/minecraft/unmapped/C_28680650"},
    {"playSound", "(Lnet/minecraft/unmapped/C_53396390;)V", "m_38883552", "net/minecraft/unmapped/C_03111506"},
    {"playSound", "(Lnet/minecraft/unmapped/C_53396390;)V", "m_76360080", "net/minecraft/unmapped/C_95503740"},
    {"pos", "", "m_07150154", "net/minecraft/unmapped/C_93396801"},
    {"rayTrace", "", "m_85711859", "net/minecraft/unmapped/C_42232651"},
    {"removePlayerFromTeams", "", "m_24765557", "net/minecraft/unmapped/C_73166169"},
    {"removePotionEffect", "", "m_30631706", "net/minecraft/unmapped/C_74425583"},
    {"removeTeam", "", "m_18544454", "net/minecraft/unmapped/C_73166169"},
    {"renderItemAndEffectIntoGUI", "", "m_28591838", "net/minecraft/unmapped/C_84615110"},
    {"renderItemIntoGUI", "", "m_88764363", "net/minecraft/unmapped/C_84615110"},
    {"resetBlockRemoving", "", "m_43278352", "net/minecraft/unmapped/C_34267874"},
    {"resetHeight", "", "m_77131355", "net/minecraft/unmapped/C_42232651"},
    {"sendChatMessage", "(Ljava/lang/String;)V", "m_06756082", "net/minecraft/unmapped/C_85740840"},
    {"sendChatMessage", "(Ljava/lang/String;)V", "m_83442988", "net/minecraft/unmapped/C_57778754"},
    {"sendUseItem", "", "m_85917970", "net/minecraft/unmapped/C_34267874"},
    {"setItemInUse", "", "m_66233697", "net/minecraft/unmapped/C_40996800"},
    {"setKeyBindState", "", "m_57566831", "net/minecraft/unmapped/C_23708450"},
    {"setNameTagVisibility", "", "m_09939469", "net/minecraft/unmapped/C_97595263"},
    {"setServerData", "", "m_23936764", "net/minecraft/client/Minecraft"},
    {"setSprinting", "", "m_48388745", "net/minecraft/unmapped/C_42232651"},
    {"shutdown", "", "m_12353564", "net/minecraft/client/Minecraft"},
    {"stopUsingItem", "", "m_87971593", "net/minecraft/unmapped/C_40996800"},
    {"swingItem", "", "m_68509015", "net/minecraft/unmapped/C_74425583"},
    {"syncCurrentPlayItem", "", "m_52287065", "net/minecraft/unmapped/C_34267874"},
    {"teleport", "", "m_54877337", "net/minecraft/unmapped/C_11176054"},
    {"toArray", "", "m_90410866", "net/minecraft/unmapped/C_93653830"},
    {"toString", "", "m_84637414", "net/minecraft/unmapped/C_67393525"},
    {"updateController", "", "m_79752542", "net/minecraft/unmapped/C_34267874"},
    {"windowClick", "", "m_01117962", "net/minecraft/unmapped/C_34267874"},
};
static const std::size_t kMethodRowCount = 464;

// The widest key in the two tables, which is the array MemberCandidates() fills
// and every caller sizes its candidate buffer to. Emitted from the tables, so no
// lookup can be handed a list narrower than the table: 28 keys are wider
// than the fixed 4 this replaced (getName answers 17 hashes, getUnlocalizedName 19,
// getBlock 5, the field name 51), and every candidate past the fourth used to be
// dropped before the JNI call that needed it.
static const std::size_t kMaxMemberCandidates = 51;
static_assert(kMaxMemberCandidates <= 64,
              "calamus189: candidate table wider than the lookups allow");

// '/'-and-'.'-insensitive class-name equality: reflection hands back dotted
// names while every signature in the bridge is slashed.
inline bool SameClassName(const char* a, const char* b) {
    if (!a || !b) return false;
    for (;; ++a, ++b) {
        const char left = (*a == '.') ? '/' : *a;
        const char right = (*b == '.') ? '/' : *b;
        if (left != right) return false;
        if (left == '\0') return true;
    }
}

// Sorted by `name`; the comparator keeps the tables binary-searchable.
struct ClassLess {
    bool operator()(const ClassRow& row, const char* key) const {
        return std::strcmp(row.name, key) < 0;
    }
    bool operator()(const char* key, const ClassRow& row) const {
        return std::strcmp(key, row.name) < 0;
    }
};

inline bool NameLess(const MemberRow& row, const char* key) {
    return std::strcmp(row.name, key) < 0;
}

inline bool NameGreater(const char* key, const MemberRow& row) {
    return std::strcmp(key, row.name) < 0;
}

template <typename Row, typename Less, std::size_t N>
inline const Row* FindFirst(const Row (&rows)[N], const char* key, Less less) {
    const Row* begin = rows;
    const Row* end = rows + N;
    const Row* hit = std::lower_bound(begin, end, key, less);
    if (hit == end || std::strcmp(hit->name, key) != 0) return nullptr;
    return hit;
}

} // namespace detail

// Set once by the 1.8.9 discovery pass when it recognises a Calamus gen2 client.
// Never set by bridge_261.cpp, so 26.x and 1.21 keep the untranslated path.
//
// Atomic: the flag is written on the discovery thread and read from every thread
// that performs a lookup, so a plain bool was a formal data race even though the
// set-once shape made it benign. Relaxed ordering is enough - the flag carries no
// data of its own, and every row it gates is const.
inline std::atomic<bool>& ActiveRef() {
    static std::atomic<bool> s_active(false);
    return s_active;
}

inline bool Active() { return ActiveRef().load(std::memory_order_relaxed); }

inline void SetActive(bool active) { ActiveRef().store(active, std::memory_order_relaxed); }

// Translate one class name. Accepts MCP (net/minecraft/client/Minecraft),
// MCP dotted (net.minecraft.client.Minecraft), Notch (ave) and Calamus itself.
// Returns `name` unchanged when the name is not in the table, so callers may
// pass Java/JDK/LWJGL names through the same call.
inline const char* TranslateClass(const char* name) {
    if (!name || !*name) return name;
    if (!Active()) return name;

    // The table is slashed; a dotted name reaches here from the reflection name
    // checks, where Class.getName() hands back a dotted Calamus name.
    char buffer[160];
    const char* key = name;
    if (!std::strchr(name, '/') && std::strchr(name, '.')) {
        const std::size_t length = std::strlen(name);
        if (length < sizeof(buffer)) {
            for (std::size_t i = 0; i < length; ++i) buffer[i] = name[i] == '.' ? '/' : name[i];
            buffer[length] = '\0';
            key = buffer;
        }
    }

    const detail::ClassRow* row =
        detail::FindFirst(detail::kClassRows, key, detail::ClassLess());
    return row ? row->calamus : name;
}

// Rewrite every L<class>; inside a JNI descriptor. Primitives, arrays and
// method signatures need no special handling: the class names are the only part
// that moves between mapping generations.
inline std::string TranslateDescriptor(const char* descriptor) {
    if (!descriptor || !*descriptor || !Active()) return std::string(descriptor ? descriptor : "");

    std::string out;
    out.reserve(std::strlen(descriptor) + 32);
    const char* cursor = descriptor;
    while (const char* start = std::strchr(cursor, 'L')) {
        const char* end = std::strchr(start + 1, ';');
        if (!end) break;
        out.append(cursor, static_cast<std::size_t>(start - cursor) + 1);
        std::string name(start + 1, static_cast<std::size_t>(end - start - 1));
        out.append(TranslateClass(name.c_str()));
        cursor = end;
    }
    out.append(cursor);
    return out;
}

// Member candidates for one lookup. `translatedDesc` is the descriptor the
// caller already rewrote; `owner` is the class being queried, when the caller
// knows it, in any spelling this file translates (an MCP name or a Calamus one).
//
// A row is emitted only when its descriptor matches (or when the name resolves to
// one hash whatever the descriptor), because a wrong candidate cannot be told
// apart from the right one by JNI: any unresolved candidate just throws. Rows for
// `owner` come first, then every other matching row, so the lookup that resolves
// on the first try is the one the caller meant - and a field a subclass shadows is
// answered by the subclass's hash, not the superclass's. Returns 0 when the name
// is not a Calamus member, and the caller then keeps the name it was given.
inline std::size_t MemberCandidates(const char* name, const char* translatedDesc, bool method,
                                    const char** out, std::size_t capacity,
                                    const char* owner = nullptr) {
    if (!name || !out || capacity == 0) return 0;
    if (!Active()) return 0;

    const detail::MemberRow* const rows =
        method ? detail::kMethodRows : detail::kFieldRows;
    const std::size_t count = method ? detail::kMethodRowCount : detail::kFieldRowCount;
    if (count == 0) return 0;

    const detail::MemberRow* hit = std::lower_bound(
        rows, rows + count, name,
        [](const detail::MemberRow& row, const char* key) { return std::strcmp(row.name, key) < 0; });
    if (hit == rows + count || std::strcmp(hit->name, name) != 0) return 0;

    // The hint arrives in whatever spelling the caller has: an MCP or Notch name
    // from TranslateField, a dotted runtime name from the lookup helpers. Rows carry
    // the Calamus owner, so translate once; a name that is not a game class keeps
    // its spelling and simply matches no row.
    const char* ownerKey = owner ? TranslateClass(owner) : nullptr;
    const bool haveOwner = ownerKey && *ownerKey;
    std::size_t written = 0;
    // Two passes over the name's rows: the first keeps the rows declared on the
    // queried class, the second every other matching row.
    for (int pass = 0; pass < 2; ++pass) {
        for (const detail::MemberRow* row = hit;
             row != rows + count && std::strcmp(row->name, name) == 0; ++row) {
            if (row->desc[0] != '\0' && (!translatedDesc || std::strcmp(row->desc, translatedDesc) != 0)) {
                continue;
            }
            const bool owned = haveOwner && row->owner[0] != '\0'
                && detail::SameClassName(row->owner, ownerKey);
            if (owned != (pass == 0)) continue;
            bool duplicate = false;
            for (std::size_t i = 0; i < written; ++i) {
                if (std::strcmp(out[i], row->calamus) == 0) { duplicate = true; break; }
            }
            if (duplicate) continue;
            if (written >= capacity) return written;
            out[written++] = row->calamus;
        }
    }
    return written;
}

// Translate one field lookup. Returns false when neither the class nor the
// member is a Calamus name, in which case the caller must keep its own spelling.
inline bool TranslateField(const char* owner, const char* name, const char* sig,
                           std::string* outName, std::string* outSig) {
    if (!Active() || !name) return false;
    const std::string rewritten = TranslateDescriptor(sig);
    const char* ownerCal = TranslateClass(owner);
    const char* candidates[detail::kMaxMemberCandidates];
    const std::size_t count = MemberCandidates(name, rewritten.c_str(), false, candidates,
                                               detail::kMaxMemberCandidates, ownerCal);
    if (count == 0) {
        // A member that is not renamed (a constructor, an enum's values(), a
        // public helper) still needs its descriptor rewritten.
        if (!sig || rewritten == sig) {
            if (!ownerCal || std::strcmp(ownerCal, owner) == 0) return false;
        }
        if (outName) *outName = name;
        if (outSig) *outSig = rewritten;
        return true;
    }
    if (outName) *outName = candidates[0];
    if (outSig) *outSig = rewritten;
    return true;
}

// Same for a method lookup. Overloads are separated by the descriptor, so the
// rewritten descriptor is what makes an overloaded name resolve to one hash.
inline bool TranslateMethod(const char* owner, const char* name, const char* sig,
                            std::string* outName, std::string* outSig) {
    if (!Active() || !name) return false;
    const std::string rewritten = TranslateDescriptor(sig);
    const char* ownerCal = TranslateClass(owner);
    const char* candidates[detail::kMaxMemberCandidates];
    const std::size_t count = MemberCandidates(name, rewritten.c_str(), true, candidates,
                                               detail::kMaxMemberCandidates, ownerCal);
    if (count == 0) {
        if (!sig || rewritten == sig) {
            if (!ownerCal || std::strcmp(ownerCal, owner) == 0) return false;
        }
        if (outName) *outName = name;
        if (outSig) *outSig = rewritten;
        return true;
    }
    if (outName) *outName = candidates[0];
    if (outSig) *outSig = rewritten;
    return true;
}

// True when `observed` (a class name read back through reflection, so dotted) is
// the Calamus spelling of the MCP class `expected`. Accepts either separator,
// because the scan sites mix Class.getName() output with slashed signatures.
inline bool MatchesClass(const char* observed, const char* expected) {
    if (!observed || !expected) return false;
    // Separator-insensitive, because the scan sites compare Class.getName()
    // output (dotted) with the slashed spellings this file uses. That comparison
    // has to work before Calamus is detected too, or the check would stop
    // matching on the clients it already matches today.
    if (detail::SameClassName(observed, expected)) return true;
    if (!Active()) return false;
    return detail::SameClassName(observed, TranslateClass(expected));
}

// True when `observed` (a name read back through reflection) is the Calamus
// spelling of the MCP member `name`. The reflection scans in bridge.cpp compare
// Class.getDeclaredMethods() names against literals such as "getHealth"; on a
// Calamus client that name comes back as m_<hash>.
inline bool MatchesMemberName(const char* observed, const char* name, const char* sig, bool method) {
    if (!observed || !name) return false;
    if (std::strcmp(observed, name) == 0) return true;
    if (!Active()) return false;
    const std::string rewritten = TranslateDescriptor(sig);
    const char* candidates[detail::kMaxMemberCandidates];
    const std::size_t count = MemberCandidates(name, rewritten.c_str(), method, candidates,
                                              detail::kMaxMemberCandidates);
    for (std::size_t i = 0; i < count; ++i) {
        if (std::strcmp(observed, candidates[i]) == 0) return true;
    }
    return false;
}

} // namespace calamus189
