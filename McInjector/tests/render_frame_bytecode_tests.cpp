#include "../src/main/cpp/render_frame_injector.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

static void Check(bool value, const char* message, const std::string& detail = "") {
    if (!value) {
        std::fprintf(stderr, "FAILED: %s", message);
        if (!detail.empty()) std::fprintf(stderr, " (%s)", detail.c_str());
        std::fprintf(stderr, "\n");
        std::exit(1);
    }
}

static void U1(std::vector<unsigned char>& v, unsigned value) {
    v.push_back(static_cast<unsigned char>(value));
}
static void U2(std::vector<unsigned char>& v, unsigned value) {
    U1(v, (value >> 8) & 0xffu);
    U1(v, value & 0xffu);
}
static void U4(std::vector<unsigned char>& v, uint32_t value) {
    U1(v, (value >> 24) & 0xffu);
    U1(v, (value >> 16) & 0xffu);
    U1(v, (value >> 8) & 0xffu);
    U1(v, value & 0xffu);
}
static void PatchU2(std::vector<unsigned char>& v, size_t at, unsigned value) {
    v[at] = static_cast<unsigned char>((value >> 8) & 0xffu);
    v[at + 1] = static_cast<unsigned char>(value & 0xffu);
}
static void PatchU4(std::vector<unsigned char>& v, size_t at, uint32_t value) {
    v[at] = static_cast<unsigned char>((value >> 24) & 0xffu);
    v[at + 1] = static_cast<unsigned char>((value >> 16) & 0xffu);
    v[at + 2] = static_cast<unsigned char>((value >> 8) & 0xffu);
    v[at + 3] = static_cast<unsigned char>(value & 0xffu);
}
static unsigned ReadU2At(const std::vector<unsigned char>& v, size_t at) {
    return (static_cast<unsigned>(v[at]) << 8) | v[at + 1];
}
static int32_t ReadS2At(const std::vector<unsigned char>& v, size_t at) {
    return static_cast<int16_t>(ReadU2At(v, at));
}
static int32_t ReadS4At(const std::vector<unsigned char>& v, size_t at) {
    const uint32_t value = (static_cast<uint32_t>(v[at]) << 24) |
                           (static_cast<uint32_t>(v[at + 1]) << 16) |
                           (static_cast<uint32_t>(v[at + 2]) << 8) |
                           static_cast<uint32_t>(v[at + 3]);
    return static_cast<int32_t>(value);
}

struct CpBuilder {
    std::vector<unsigned char> data;
    uint16_t count;
    CpBuilder() : count(1) {}
    uint16_t Utf8(const std::string& value) {
        const uint16_t idx = count++;
        U1(data, 1);
        U2(data, static_cast<unsigned>(value.size()));
        data.insert(data.end(), value.begin(), value.end());
        return idx;
    }
    uint16_t ClassIndex(uint16_t nameIdx) {
        const uint16_t idx = count++;
        U1(data, 7);
        U2(data, nameIdx);
        return idx;
    }
    uint16_t Class(const std::string& internalName) {
        return ClassIndex(Utf8(internalName));
    }
    uint16_t NameAndType(uint16_t nameIdx, uint16_t descIdx) {
        const uint16_t idx = count++;
        U1(data, 12);
        U2(data, nameIdx);
        U2(data, descIdx);
        return idx;
    }
    uint16_t Fieldref(uint16_t clsIdx, const std::string& name, const std::string& desc) {
        const uint16_t nt = NameAndType(Utf8(name), Utf8(desc));
        const uint16_t idx = count++;
        U1(data, 9);
        U2(data, clsIdx);
        U2(data, nt);
        return idx;
    }
    uint16_t Methodref(uint16_t clsIdx, const std::string& name, const std::string& desc) {
        const uint16_t nt = NameAndType(Utf8(name), Utf8(desc));
        const uint16_t idx = count++;
        U1(data, 10);
        U2(data, clsIdx);
        U2(data, nt);
        return idx;
    }
    uint16_t InterfaceMethodref(uint16_t clsIdx, const std::string& name,
                                const std::string& desc) {
        const uint16_t nt = NameAndType(Utf8(name), Utf8(desc));
        const uint16_t idx = count++;
        U1(data, 11);
        U2(data, clsIdx);
        U2(data, nt);
        return idx;
    }
};

struct MethodAttr {
    uint16_t name;
    std::vector<unsigned char> body;
};

struct MethodBuilder {
    uint16_t access;
    uint16_t name;
    uint16_t desc;
    uint16_t maxStack;
    uint16_t maxLocals;
    std::vector<unsigned char> code;
    std::vector<unsigned char> exceptions;
    uint16_t exCount;
    std::vector<MethodAttr> attrs;

    MethodBuilder()
        : access(0x0001), name(0), desc(0), maxStack(0), maxLocals(16), exCount(0) {}
};

static std::vector<unsigned char> BuildClass(CpBuilder& cp, uint16_t thisClass,
                                             uint16_t superClass, uint16_t codeName,
                                             const MethodBuilder& method) {
    std::vector<unsigned char> out;
    U4(out, 0xcafebabeu);
    U2(out, 0);
    U2(out, 52); // Java 8
    U2(out, cp.count);
    out.insert(out.end(), cp.data.begin(), cp.data.end());
    U2(out, 0x0021); // public super
    U2(out, thisClass);
    U2(out, superClass);
    U2(out, 0); // interfaces
    U2(out, 0); // fields
    U2(out, 1); // methods
    U2(out, method.access);
    U2(out, method.name);
    U2(out, method.desc);
    U2(out, 1); // one Code attribute

    std::vector<unsigned char> body;
    U2(body, method.maxStack);
    U2(body, method.maxLocals);
    U4(body, static_cast<uint32_t>(method.code.size()));
    body.insert(body.end(), method.code.begin(), method.code.end());
    U2(body, method.exCount);
    body.insert(body.end(), method.exceptions.begin(), method.exceptions.end());
    U2(body, static_cast<uint16_t>(method.attrs.size()));
    for (size_t i = 0; i < method.attrs.size(); ++i) {
        U2(body, method.attrs[i].name);
        U4(body, static_cast<uint32_t>(method.attrs[i].body.size()));
        body.insert(body.end(), method.attrs[i].body.begin(), method.attrs[i].body.end());
    }
    U2(out, codeName);
    U4(out, static_cast<uint32_t>(body.size()));
    out.insert(out.end(), body.begin(), body.end());
    U2(out, 0); // class attributes
    return out;
}

static void BuildLineNumberBody(std::vector<unsigned char>& out,
                                const std::vector<std::pair<uint16_t, uint16_t>>& entries) {
    U2(out, static_cast<uint16_t>(entries.size()));
    for (size_t i = 0; i < entries.size(); ++i) {
        U2(out, entries[i].first);
        U2(out, entries[i].second);
    }
}

struct LvtEntry {
    uint16_t start;
    uint16_t span;
    uint16_t name;
    uint16_t desc;
    uint16_t slot;
};

static void BuildLvtBody(std::vector<unsigned char>& out,
                         const std::vector<LvtEntry>& entries) {
    U2(out, static_cast<uint16_t>(entries.size()));
    for (size_t i = 0; i < entries.size(); ++i) {
        U2(out, entries[i].start);
        U2(out, entries[i].span);
        U2(out, entries[i].name);
        U2(out, entries[i].desc);
        U2(out, entries[i].slot);
    }
}

// ---------- Parsed Code attribute helpers ----------

struct ParsedException {
    uint16_t start;
    uint16_t end;
    uint16_t handler;
    uint16_t type;
};

struct ParsedAttr {
    std::string name;
    std::vector<unsigned char> body;
};

struct ParsedCode {
    uint16_t maxStack;
    uint16_t maxLocals;
    std::vector<unsigned char> code;
    std::vector<ParsedException> exceptions;
    std::vector<ParsedAttr> attrs;
};

static bool ExtractFirstCode(const std::vector<unsigned char>& bytes,
                             ParsedCode& out,
                             std::vector<cfinject::detail::CpEntry>& cpOut) {
    using namespace cfinject::detail;
    Reader r(bytes.data(), bytes.size());
    uint32_t magic = 0;
    uint16_t minor = 0, major = 0, cpCount = 0;
    if (!r.u4(magic) || magic != 0xcafebabeu || !r.u2(minor) || !r.u2(major) ||
        !r.u2(cpCount)) return false;
    std::string err;
    if (!ParseConstantPool(r, cpCount, cpOut, err)) return false;
    uint16_t access = 0, thisClass = 0, superClass = 0, ifaceCount = 0;
    if (!r.u2(access) || !r.u2(thisClass) || !r.u2(superClass) || !r.u2(ifaceCount)) return false;
    r.at += ifaceCount * 2u;
    uint16_t fieldCount = 0;
    if (!r.u2(fieldCount)) return false;
    for (uint16_t i = 0; i < fieldCount; ++i) {
        uint16_t a = 0, n = 0, d = 0, attrs = 0;
        if (!r.u2(a) || !r.u2(n) || !r.u2(d) || !r.u2(attrs)) return false;
        for (uint16_t j = 0; j < attrs; ++j) {
            uint16_t an = 0; uint32_t al = 0; const unsigned char* body = nullptr;
            if (!r.u2(an) || !r.u4(al) || !r.take(al, body)) return false;
        }
    }
    uint16_t methodCount = 0;
    if (!r.u2(methodCount) || methodCount == 0) return false;
    for (uint16_t m = 0; m < methodCount; ++m) {
        uint16_t ma = 0, mn = 0, md = 0, mac = 0;
        if (!r.u2(ma) || !r.u2(mn) || !r.u2(md) || !r.u2(mac)) return false;
        for (uint16_t a = 0; a < mac; ++a) {
            uint16_t an = 0; uint32_t al = 0; const unsigned char* body = nullptr;
            if (!r.u2(an) || !r.u4(al) || !r.take(al, body)) return false;
            if (m == 0 && Utf8(cpOut, an) == "Code") {
                Reader cr(body, al);
                if (!cr.u2(out.maxStack) || !cr.u2(out.maxLocals) ||
                    !cr.u4(magic) || !cr.has(magic)) return false;
                const unsigned char* codePtr = nullptr;
                if (!cr.take(magic, codePtr)) return false;
                out.code.assign(codePtr, codePtr + magic);
                uint16_t exCount = 0;
                if (!cr.u2(exCount)) return false;
                out.exceptions.clear();
                for (uint16_t e = 0; e < exCount; ++e) {
                    ParsedException pe;
                    if (!cr.u2(pe.start) || !cr.u2(pe.end) || !cr.u2(pe.handler) ||
                        !cr.u2(pe.type)) return false;
                    out.exceptions.push_back(pe);
                }
                uint16_t attrCount = 0;
                if (!cr.u2(attrCount)) return false;
                out.attrs.clear();
                for (uint16_t k = 0; k < attrCount; ++k) {
                    uint16_t kn = 0; uint32_t kl = 0; const unsigned char* kb = nullptr;
                    if (!cr.u2(kn) || !cr.u4(kl) || !cr.take(kl, kb)) return false;
                    ParsedAttr pa;
                    pa.name = Utf8(cpOut, kn);
                    pa.body.assign(kb, kb + kl);
                    out.attrs.push_back(pa);
                }
                return cr.at == al;
            }
        }
    }
    return false;
}

static const ParsedAttr* FindAttr(const ParsedCode& code, const std::string& name) {
    for (size_t i = 0; i < code.attrs.size(); ++i) {
        if (code.attrs[i].name == name) return &code.attrs[i];
    }
    return nullptr;
}

static bool CodeHasInvokeStaticTo(const std::vector<unsigned char>& code,
                                  const std::vector<cfinject::detail::CpEntry>& cp,
                                  const std::string& owner, const std::string& name,
                                  const std::string& desc,
                                  std::vector<size_t>* callOffsets = nullptr) {
    bool found = false;
    for (size_t i = 0; i + 2 < code.size(); ++i) {
        if (code[i] != 0xb8) continue;
        const uint16_t ref = static_cast<uint16_t>((code[i + 1] << 8) | code[i + 2]);
        if (cfinject::detail::IsCallbackRef(cp, ref, owner, name, desc)) {
            found = true;
            if (callOffsets) callOffsets->push_back(i);
        }
    }
    return found;
}

static bool WalkInstructions(const std::vector<unsigned char>& code,
                             std::vector<uint32_t>& starts, std::string& error) {
    return freecam_bc::detail::CollectInsnStartsWithSwitch(
        code.data(), static_cast<uint32_t>(code.size()), starts, error);
}

// ---------- Fixture: 26.3 renderLevel()V ----------

static std::vector<unsigned char> BuildRenderLevel263(bool breakAnchor) {
    CpBuilder cp;
    const uint16_t thisClass = cp.Class("net/minecraft/client/renderer/GameRenderer");
    const uint16_t superClass = cp.Class("java/lang/Object");
    const uint16_t codeName = cp.Utf8("Code");
    const uint16_t methodName = cp.Utf8("renderLevel");
    const uint16_t methodDesc = cp.Utf8("()V");

    const uint16_t projBufClass = cp.Class("net/minecraft/client/renderer/ProjectionMatrixBuffer");
    const uint16_t projBufField = cp.Fieldref(
        thisClass, "levelProjectionMatrixBuffer",
        "Lnet/minecraft/client/renderer/ProjectionMatrixBuffer;");
    const uint16_t cameraClass = cp.Class(
        "net/minecraft/client/renderer/state/level/CameraRenderState");
    const uint16_t camProjField = cp.Fieldref(
        cameraClass, "projectionMatrix", "Lorg/joml/Matrix4f;");
    const uint16_t matrixClass = cp.Class("org/joml/Matrix4f");
    const uint16_t matrixCtor = cp.Methodref(matrixClass, "<init>",
                                             "(Lorg/joml/Matrix4fc;)V");
    const uint16_t getBuffer = cp.Methodref(
        projBufClass, "getBuffer",
        "(Lorg/joml/Matrix4f;)Lcom/mojang/blaze3d/buffers/GpuBufferSlice;");
    const uint16_t projTypeClass = cp.Class("com/mojang/blaze3d/ProjectionType");
    const uint16_t perspectiveField = cp.Fieldref(
        projTypeClass, "PERSPECTIVE", "Lcom/mojang/blaze3d/ProjectionType;");
    const uint16_t renderSystemClass = cp.Class("com/mojang/blaze3d/systems/RenderSystem");
    const uint16_t setProjection = cp.Methodref(
        renderSystemClass, "setProjectionMatrix",
        "(Lcom/mojang/blaze3d/buffers/GpuBufferSlice;Lcom/mojang/blaze3d/ProjectionType;)V");
    const uint16_t levelStateClass = cp.Class(
        "net/minecraft/client/renderer/state/level/LevelRenderState");
    const uint16_t partialField = cp.Fieldref(levelStateClass, "worldPartialTicks", "F");

    std::vector<unsigned char> code;
    U1(code, 0x01);              // aconst_null (dummy camera state ref)
    U1(code, 0x3a); U1(code, 5); // astore 5 (cameraStateSlot)
    U1(code, 0xbb); U2(code, matrixClass); // new Matrix4f
    U1(code, 0x59);              // dup
    U1(code, 0x19); U1(code, 5); // aload 5
    U1(code, 0xb4); U2(code, camProjField); // getfield projectionMatrix
    U1(code, 0xb7); U2(code, matrixCtor);   // invokespecial Matrix4f.<init>
    U1(code, 0x3a); U1(code, 6); // astore 6 (finalProjSlot)
    U1(code, 0x03); U1(code, 0x3c); // iconst_0; istore_1
    U1(code, 0x2a);              // aload_0
    U1(code, 0xb4); U2(code, partialField); // getfield worldPartialTicks:F
    U1(code, 0x38); U1(code, 8); // fstore 8 (partialTicksSlot)
    U1(code, 0x00);              // nop
    // Anchor at pc 26.
    U1(code, 0x2a);              // aload_0
    U1(code, 0xb4); U2(code, projBufField); // getfield levelProjectionMatrixBuffer
    U1(code, 0x19); U1(code, 6); // aload 6
    U1(code, 0xb6); U2(code, getBuffer); // invokevirtual getBuffer(Matrix4f)
    U1(code, 0xb2); U2(code, perspectiveField); // getstatic PERSPECTIVE
    if (breakAnchor) {
        U1(code, 0x00); U2(code, 0); // nop nop nop instead of setProjectionMatrix
    } else {
        U1(code, 0xb8); U2(code, setProjection); // invokestatic setProjectionMatrix
    }
    U1(code, 0xb1); // return

    MethodBuilder m;
    m.name = methodName;
    m.desc = methodDesc;
    m.maxStack = 1;
    m.maxLocals = 9;
    m.code = code;
    return BuildClass(cp, thisClass, superClass, codeName, m);
}

// ---------- Fixture: 26.1 renderLevel(DeltaTracker)V with rich metadata ----------

struct Fixture261 {
    std::vector<unsigned char> bytes;
    uint32_t anchorPc;
    uint32_t newPc;
    uint32_t returnPc;
    uint32_t branchPc;
    uint32_t switchPc;
    uint32_t objectInitPc;
};

static Fixture261 BuildRenderLevel261(bool breakAnchor) {
    Fixture261 f = {};
    CpBuilder cp;
    const uint16_t thisClass = cp.Class("net/minecraft/client/renderer/GameRenderer");
    const uint16_t superClass = cp.Class("java/lang/Object");
    const uint16_t codeName = cp.Utf8("Code");
    const uint16_t lineName = cp.Utf8("LineNumberTable");
    const uint16_t lvtName = cp.Utf8("LocalVariableTable");
    const uint16_t stackMapName = cp.Utf8("StackMapTable");
    const uint16_t methodName = cp.Utf8("renderLevel");
    const uint16_t methodDesc = cp.Utf8("(Lnet/minecraft/client/DeltaTracker;)V");

    const uint16_t deltaClass = cp.Class("net/minecraft/client/DeltaTracker");
    const uint16_t tickProgress = cp.InterfaceMethodref(
        deltaClass, "getGameTimeDeltaPartialTick", "(Z)F");
    const uint16_t projBufClass = cp.Class("net/minecraft/client/renderer/ProjectionMatrixBuffer");
    const uint16_t projBufField = cp.Fieldref(
        thisClass, "levelProjectionMatrixBuffer",
        "Lnet/minecraft/client/renderer/ProjectionMatrixBuffer;");
    const uint16_t cameraClass = cp.Class(
        "net/minecraft/client/renderer/state/level/CameraRenderState");
    const uint16_t camProjField = cp.Fieldref(
        cameraClass, "projectionMatrix", "Lorg/joml/Matrix4f;");
    const uint16_t matrixClass = cp.Class("org/joml/Matrix4f");
    const uint16_t matrixCtor = cp.Methodref(matrixClass, "<init>",
                                             "(Lorg/joml/Matrix4fc;)V");
    const uint16_t getBuffer = cp.Methodref(
        projBufClass, "getBuffer",
        "(Lorg/joml/Matrix4f;)Lcom/mojang/blaze3d/buffers/GpuBufferSlice;");
    const uint16_t projTypeClass = cp.Class("com/mojang/blaze3d/ProjectionType");
    const uint16_t perspectiveField = cp.Fieldref(
        projTypeClass, "PERSPECTIVE", "Lcom/mojang/blaze3d/ProjectionType;");
    const uint16_t renderSystemClass = cp.Class("com/mojang/blaze3d/systems/RenderSystem");
    const uint16_t setProjection = cp.Methodref(
        renderSystemClass, "setProjectionMatrix",
        "(Lcom/mojang/blaze3d/buffers/GpuBufferSlice;Lcom/mojang/blaze3d/ProjectionType;)V");
    const uint16_t objectClass = cp.Class("java/lang/Object");
    const uint16_t objectCtor = cp.Methodref(objectClass, "<init>", "()V");
    const uint16_t camVarName = cp.Utf8("cam");
    const uint16_t objVarName = cp.Utf8("obj");
    const uint16_t objectDesc = cp.Utf8("Ljava/lang/Object;");

    std::vector<unsigned char> code;
    U1(code, 0x2b);                            // aload_1 (DeltaTracker)
    U1(code, 0x03);                            // iconst_0
    U1(code, 0xb9); U2(code, tickProgress); U1(code, 1); U1(code, 0); // invokeinterface
    U1(code, 0x45);                            // fstore_2 (partialTicksSlot=2)
    U1(code, 0x01);                            // aconst_null
    U1(code, 0x3a); U1(code, 8);               // astore 8 (cameraStateSlot=8)
    U1(code, 0xbb); U2(code, matrixClass);     // new Matrix4f
    U1(code, 0x59);                            // dup
    U1(code, 0x19); U1(code, 8);               // aload 8
    U1(code, 0xb4); U2(code, camProjField);    // getfield projectionMatrix
    U1(code, 0xb7); U2(code, matrixCtor);      // invokespecial
    U1(code, 0x3a); U1(code, 10);              // astore 10 (finalProjSlot=10)

    // Branch to the anchor (pc 26 -> target anchorPc placeholder).
    U1(code, 0x03);                            // iconst_0
    const uint32_t branchPc = static_cast<uint32_t>(code.size());
    U1(code, 0x99); U2(code, 0);               // ifeq anchorPc (patched)
    const size_t branchOperandAt = code.size() - 2;

    // tableswitch at pc 30, padded to 32. default -> anchor, case0 -> return,
    // case1 -> new pc.
    U1(code, 0x03);                            // iconst_0
    const uint32_t switchPc = static_cast<uint32_t>(code.size());
    U1(code, 0xaa);
    while ((code.size() & 3u) != 0) U1(code, 0);
    const size_t switchDefaultAt = code.size(); U4(code, 0);
    U4(code, 0); // low 0
    U4(code, 1); // high 1
    const size_t switchCase0At = code.size(); U4(code, 0);
    const size_t switchCase1At = code.size(); U4(code, 0);

    const uint32_t anchorPc = static_cast<uint32_t>(code.size());
    U1(code, 0x2a);                            // aload_0
    U1(code, 0xb4); U2(code, projBufField);    // getfield levelProjectionMatrixBuffer
    U1(code, 0x19); U1(code, 10);              // aload 10
    U1(code, 0xb6); U2(code, getBuffer);       // invokevirtual getBuffer(Matrix4f)
    U1(code, 0xb2); U2(code, perspectiveField);// getstatic PERSPECTIVE
    if (breakAnchor) {
        U1(code, 0x00); U2(code, 0);           // nop nop nop
    } else {
        U1(code, 0xb8); U2(code, setProjection); // invokestatic setProjectionMatrix
    }

    // New object after the anchor: its `new` pc is referenced by a tag-8
    // Uninitialized verification type in the StackMapTable.
    const uint32_t newPc = static_cast<uint32_t>(code.size());
    U1(code, 0xbb); U2(code, objectClass);     // new java/lang/Object
    const uint32_t objectInitPc = static_cast<uint32_t>(code.size());
    U1(code, 0x59);                            // dup
    U1(code, 0xb7); U2(code, objectCtor);      // invokespecial Object.<init>
    U1(code, 0x3a); U1(code, 9);               // astore 9
    U1(code, 0x00);                            // nop
    const uint32_t returnPc = static_cast<uint32_t>(code.size());
    U1(code, 0xb1);                            // return

    // Patch branch/switch targets now that offsets are known.
    PatchU2(code, branchOperandAt,
            static_cast<unsigned>(static_cast<int32_t>(anchorPc) -
                                  static_cast<int32_t>(branchPc)));
    PatchU4(code, switchDefaultAt,
            static_cast<uint32_t>(static_cast<int32_t>(anchorPc) -
                                  static_cast<int32_t>(switchPc)));
    PatchU4(code, switchCase0At,
            static_cast<uint32_t>(static_cast<int32_t>(returnPc) -
                                  static_cast<int32_t>(switchPc)));
    PatchU4(code, switchCase1At,
            static_cast<uint32_t>(static_cast<int32_t>(newPc) -
                                  static_cast<int32_t>(switchPc)));

    MethodBuilder m;
    m.name = methodName;
    m.desc = methodDesc;
    m.maxStack = 1;
    m.maxLocals = 12;
    m.code = code;
    m.exCount = 1;
    U2(m.exceptions, 0);
    U2(m.exceptions, anchorPc);
    U2(m.exceptions, returnPc);
    U2(m.exceptions, 0); // finally

    std::vector<unsigned char> lineBody;
    std::vector<std::pair<uint16_t, uint16_t>> lines;
    lines.push_back(std::make_pair(static_cast<uint16_t>(0), static_cast<uint16_t>(10)));
    lines.push_back(std::make_pair(static_cast<uint16_t>(anchorPc), static_cast<uint16_t>(20)));
    lines.push_back(std::make_pair(static_cast<uint16_t>(returnPc), static_cast<uint16_t>(30)));
    BuildLineNumberBody(lineBody, lines);
    MethodAttr lineAttr; lineAttr.name = lineName; lineAttr.body = lineBody;
    m.attrs.push_back(lineAttr);

    std::vector<unsigned char> lvtBody;
    std::vector<LvtEntry> lvt;
    LvtEntry e1 = { 0, static_cast<uint16_t>(anchorPc), camVarName, objectDesc, 8 };
    LvtEntry e2 = { static_cast<uint16_t>(anchorPc),
                    static_cast<uint16_t>(newPc - anchorPc), objVarName, objectDesc, 10 };
    lvt.push_back(e1);
    lvt.push_back(e2);
    BuildLvtBody(lvtBody, lvt);
    MethodAttr lvtAttr; lvtAttr.name = lvtName; lvtAttr.body = lvtBody;
    m.attrs.push_back(lvtAttr);

    // StackMapTable: full_frame at anchor (empty locals/stack), full_frame at
    // newPc with one Uninitialized(offset = newPc) local.
    std::vector<unsigned char> smt;
    U2(smt, 2); // entries
    U1(smt, 255); U2(smt, anchorPc); U2(smt, 0); U2(smt, 0);
    U1(smt, 255); U2(smt, newPc - anchorPc - 1); U2(smt, 1); U1(smt, 8); U2(smt, newPc); U2(smt, 0);
    MethodAttr smtAttr; smtAttr.name = stackMapName; smtAttr.body = smt;
    m.attrs.push_back(smtAttr);

    f.bytes = BuildClass(cp, thisClass, superClass, codeName, m);
    f.anchorPc = anchorPc;
    f.newPc = newPc;
    f.returnPc = returnPc;
    f.branchPc = branchPc;
    f.switchPc = switchPc;
    f.objectInitPc = objectInitPc;
    return f;
}

// ---------- Fixture: 1.21 renderLevel(DeltaTracker)V ----------

struct Fixture121 {
    std::vector<unsigned char> bytes;
    uint32_t return1Pc;
    uint32_t return2Pc;
    uint32_t branchPc;
};

static Fixture121 BuildRenderLevel121() {
    Fixture121 f = {};
    CpBuilder cp;
    const uint16_t thisClass = cp.Class("net/minecraft/client/renderer/GameRenderer");
    const uint16_t superClass = cp.Class("java/lang/Object");
    const uint16_t codeName = cp.Utf8("Code");
    const uint16_t lineName = cp.Utf8("LineNumberTable");
    const uint16_t stackMapName = cp.Utf8("StackMapTable");
    const uint16_t methodName = cp.Utf8("renderLevel");
    const uint16_t methodDesc = cp.Utf8("(Lnet/minecraft/client/DeltaTracker;)V");

    std::vector<unsigned char> code;
    U1(code, 0x03);                    // pc0 iconst_0
    const uint32_t branchPc = 1;
    U1(code, 0x99); U2(code, 0);       // pc1 ifeq pc6 (patched)
    const size_t branchOperandAt = code.size() - 2;
    const uint32_t return1Pc = 4;
    U1(code, 0xb1);                    // pc4 return
    U1(code, 0x00);                    // pc5 nop
    const uint32_t return2Pc = 6;
    U1(code, 0xb1);                    // pc6 return
    PatchU2(code, branchOperandAt,
            static_cast<unsigned>(static_cast<int32_t>(return2Pc) -
                                  static_cast<int32_t>(branchPc)));

    MethodBuilder m;
    m.name = methodName;
    m.desc = methodDesc;
    m.maxStack = 1;
    m.maxLocals = 4;
    m.code = code;

    std::vector<unsigned char> lines;
    std::vector<std::pair<uint16_t, uint16_t>> lineEntries;
    lineEntries.push_back(std::make_pair(0, 10));
    lineEntries.push_back(std::make_pair(4, 20));
    lineEntries.push_back(std::make_pair(6, 30));
    BuildLineNumberBody(lines, lineEntries);
    MethodAttr lineAttr; lineAttr.name = lineName; lineAttr.body = lines;
    m.attrs.push_back(lineAttr);

    std::vector<unsigned char> smt;
    U2(smt, 1);
    U1(smt, 6); // same_frame delta 6 -> absolute 6 (return2)
    MethodAttr smtAttr; smtAttr.name = stackMapName; smtAttr.body = smt;
    m.attrs.push_back(smtAttr);

    f.bytes = BuildClass(cp, thisClass, superClass, codeName, m);
    f.return1Pc = return1Pc;
    f.return2Pc = return2Pc;
    f.branchPc = branchPc;
    return f;
}

// ---------- Fixture: 1.8.9 setupCameraTransform(FI)V ----------

struct Fixture189 {
    std::vector<unsigned char> bytes;
    uint32_t return1Pc;
    uint32_t return2Pc;
    uint32_t branchPc;
};

static Fixture189 BuildLegacyCamera189() {
    Fixture189 f = {};
    CpBuilder cp;
    const uint16_t thisClass = cp.Class("net/minecraft/client/renderer/EntityRenderer");
    const uint16_t superClass = cp.Class("java/lang/Object");
    const uint16_t codeName = cp.Utf8("Code");
    const uint16_t methodName = cp.Utf8("setupCameraTransform");
    const uint16_t methodDesc = cp.Utf8("(FI)V");

    std::vector<unsigned char> code;
    U1(code, 0x03);                    // pc0 iconst_0
    const uint32_t branchPc = 1;
    U1(code, 0x99); U2(code, 0);       // pc1 ifeq pc6
    const size_t branchOperandAt = code.size() - 2;
    const uint32_t return1Pc = 4;
    U1(code, 0xb1);                    // pc4 return
    U1(code, 0x00);                    // pc5 nop
    const uint32_t return2Pc = 6;
    U1(code, 0xb1);                    // pc6 return
    PatchU2(code, branchOperandAt,
            static_cast<unsigned>(static_cast<int32_t>(return2Pc) -
                                  static_cast<int32_t>(branchPc)));

    MethodBuilder m;
    m.name = methodName;
    m.desc = methodDesc;
    m.maxStack = 0; // must be bumped to >= 1
    m.maxLocals = 4;
    m.code = code;
    f.bytes = BuildClass(cp, thisClass, superClass, codeName, m);
    f.return1Pc = return1Pc;
    f.return2Pc = return2Pc;
    f.branchPc = branchPc;
    return f;
}

// ---------- Fixture with an unknown/reserved opcode ----------

static std::vector<unsigned char> BuildBadOpcodeFixture() {
    CpBuilder cp;
    const uint16_t thisClass = cp.Class("net/minecraft/client/renderer/GameRenderer");
    const uint16_t superClass = cp.Class("java/lang/Object");
    const uint16_t codeName = cp.Utf8("Code");
    const uint16_t methodName = cp.Utf8("renderLevel");
    const uint16_t methodDesc = cp.Utf8("(Lnet/minecraft/client/DeltaTracker;)V");
    std::vector<unsigned char> code;
    U1(code, 0xca); // breakpoint/reserved opcode
    U1(code, 0xb1);
    MethodBuilder m;
    m.name = methodName;
    m.desc = methodDesc;
    m.maxStack = 1;
    m.maxLocals = 2;
    m.code = code;
    return BuildClass(cp, thisClass, superClass, codeName, m);
}

// ---------- Tests ----------

static bool ContainsBytes(const std::vector<unsigned char>& bytes, const std::string& text) {
    return std::search(bytes.begin(), bytes.end(), text.begin(), text.end()) != bytes.end();
}

static void TestHelperClass() {
    const std::vector<unsigned char> bytes = render_frame_bc::BuildRenderFrameHookClass();
    Check(bytes.size() > 64, "helper class generated");
    std::string error;
    Check(render_frame_bc::ValidateRenderFrameHookClass(bytes, &error),
          "helper class validates", error);
    Check(ContainsBytes(bytes, "lc/aoko/RenderFrameHook"), "helper class has expected name");
    Check(ContainsBytes(bytes, "onRenderLevel") &&
          ContainsBytes(bytes, "(Ljava/lang/Object;Ljava/lang/Object;F)V"),
          "helper has onRenderLevel native method");
    Check(ContainsBytes(bytes, "onLegacyModernFrame") &&
          ContainsBytes(bytes, "(Ljava/lang/Object;Ljava/lang/Object;)V"),
          "helper has onLegacyModernFrame native method");
    Check(ContainsBytes(bytes, "onLegacyCameraSetup") &&
          ContainsBytes(bytes, "(F)V"),
          "helper has onLegacyCameraSetup native method");

    // No Minecraft class references anywhere in the helper class bytes.
    Check(!ContainsBytes(bytes, "net/minecraft") && !ContainsBytes(bytes, "net.minecraft"),
          "helper class has no Minecraft references");

    // Truncation and foreign class bytes are rejected.
    std::vector<unsigned char> truncated(bytes.begin(), bytes.begin() + 20);
    Check(!render_frame_bc::ValidateRenderFrameHookClass(truncated, &error),
          "truncated helper rejected");
    const std::vector<unsigned char> reachHelper =
        reachinject::BuildNativeReachCallbackClass("lc/aoko/NativeReachHook");
    Check(!render_frame_bc::ValidateRenderFrameHookClass(reachHelper, &error),
          "unrelated helper rejected");

    // Mutating the superclass to a Minecraft class must be rejected.
    std::vector<unsigned char> bad = bytes;
    const std::string objectName = "java/lang/Object";
    const std::string fakeName = "net/minecraft/XX";
    Check(objectName.size() == fakeName.size(), "fake class name same length");
    for (size_t i = 0; i + objectName.size() <= bad.size(); ++i) {
        if (std::memcmp(&bad[i], objectName.data(), objectName.size()) == 0) {
            std::memcpy(&bad[i], fakeName.data(), fakeName.size());
        }
    }
    Check(!render_frame_bc::ValidateRenderFrameHookClass(bad, &error),
          "helper with Minecraft reference rejected");
}

static void TestModern263() {
    const std::vector<unsigned char> fixture = BuildRenderLevel263(false);
    const render_frame_bc::RewriteResult res = render_frame_bc::InjectModernRenderLevel(
        fixture.data(), fixture.size(), { "renderLevel" });
    Check(res.ok && res.changed, "26.3 renderLevel rewritten", res.error);
    Check(res.matchedMethods == 1 && res.injectedMethods == 1, "26.3 one method injected");

    ParsedCode parsed;
    std::vector<cfinject::detail::CpEntry> cp;
    Check(ExtractFirstCode(res.bytes, parsed, cp), "26.3 code attribute parsed");
    Check(parsed.maxStack >= 3, "26.3 max_stack bumped to at least 3");
    std::vector<size_t> calls;
    Check(CodeHasInvokeStaticTo(parsed.code, cp, "lc/aoko/RenderFrameHook",
                                "onRenderLevel",
                                "(Ljava/lang/Object;Ljava/lang/Object;F)V", &calls),
          "26.3 invokestatic callback present");
    Check(calls.size() == 1, "26.3 single callback call");
    const size_t callAt = calls[0];
    Check(callAt >= 6, "26.3 callback has load prefix");
    // Blob: aload 5 (19 05), aload 6 (19 06), fload 8 (17 08), invokestatic, 3 nops.
    const size_t blobStart = callAt - 6;
    Check(parsed.code[blobStart] == 0x19 && parsed.code[blobStart + 1] == 5,
          "26.3 cam local loaded from slot 5");
    Check(parsed.code[blobStart + 2] == 0x19 && parsed.code[blobStart + 3] == 6,
          "26.3 projection local loaded from slot 6");
    Check(parsed.code[blobStart + 4] == 0x17 && parsed.code[blobStart + 5] == 8,
          "26.3 partialTicks local loaded from slot 8");
    // 2 + 2 + 2 + 3 = 9 -> 3 nops -> 12 bytes, 4-byte aligned.
    Check(callAt + 3 + 3 < parsed.code.size(), "26.3 nop padding present");
    for (int i = 0; i < 3; ++i) {
        Check(parsed.code[callAt + 3 + i] == 0x00, "26.3 padding byte is nop");
    }
    // Original anchor follows immediately after the 12-byte blob.
    const size_t anchorAt = blobStart + 12;
    Check(parsed.code[anchorAt] == 0x2a && parsed.code[anchorAt + 1] == 0xb4,
          "26.3 anchor follows inserted blob");
    Check(static_cast<uint32_t>(anchorAt) == 26 + 12, "26.3 blob inserted at anchor");
    Check((anchorAt - blobStart) % 4 == 0, "26.3 blob length is 4-byte aligned");

    std::vector<uint32_t> starts;
    std::string walkError;
    Check(WalkInstructions(parsed.code, starts, walkError), "26.3 rewritten code walks", walkError);

    const render_frame_bc::RewriteResult again = render_frame_bc::InjectModernRenderLevel(
        res.bytes.data(), res.bytes.size(), { "renderLevel" });
    Check(again.ok && !again.changed && again.alreadyInjected,
          "26.3 second rewrite is idempotent", again.error);
    Check(again.bytes == res.bytes, "26.3 idempotent bytes unchanged");

    const render_frame_bc::RewriteResult wrongName = render_frame_bc::InjectModernRenderLevel(
        fixture.data(), fixture.size(), { "notRenderLevel" });
    Check(!wrongName.ok, "26.3 wrong method name rejected");

    const std::vector<unsigned char> broken = BuildRenderLevel263(true);
    const render_frame_bc::RewriteResult malformed = render_frame_bc::InjectModernRenderLevel(
        broken.data(), broken.size(), { "renderLevel" });
    Check(!malformed.ok, "26.3 malformed anchor rejected");
    Check(!malformed.error.empty(), "26.3 malformed anchor reports error");
}

static void TestModern261Rich() {
    const Fixture261 fixture = BuildRenderLevel261(false);
    const render_frame_bc::RewriteResult res = render_frame_bc::InjectModernRenderLevel(
        fixture.bytes.data(), fixture.bytes.size(), { "renderLevel" });
    Check(res.ok && res.changed, "26.1 renderLevel rewritten", res.error);
    Check(res.matchedMethods == 1 && res.injectedMethods == 1, "26.1 one method injected");

    ParsedCode parsed;
    std::vector<cfinject::detail::CpEntry> cp;
    Check(ExtractFirstCode(res.bytes, parsed, cp), "26.1 code attribute parsed");
    Check(parsed.maxStack >= 3, "26.1 max_stack bumped to at least 3");
    std::vector<size_t> calls;
    Check(CodeHasInvokeStaticTo(parsed.code, cp, "lc/aoko/RenderFrameHook",
                                "onRenderLevel",
                                "(Ljava/lang/Object;Ljava/lang/Object;F)V", &calls),
          "26.1 invokestatic callback present");
    Check(calls.size() == 1, "26.1 single callback call");
    const size_t callAt = calls[0];
    const size_t blobStart = callAt - 5;
    // 26.1: aload 8 (19 08), aload 10 (19 0a), fload_2 (24), invokestatic = 8 bytes.
    Check(parsed.code[blobStart] == 0x19 && parsed.code[blobStart + 1] == 8,
          "26.1 cam local loaded from slot 8");
    Check(parsed.code[blobStart + 2] == 0x19 && parsed.code[blobStart + 3] == 10,
          "26.1 projection local loaded from slot 10");
    Check(parsed.code[blobStart + 4] == 0x24, "26.1 partialTicks fload_2");
    Check(blobStart == fixture.anchorPc, "26.1 blob starts at anchor old pc");
    Check(callAt + 3 == blobStart + 8, "26.1 blob length is 8 (already aligned)");
    Check(parsed.code[blobStart + 8] == 0x2a && parsed.code[blobStart + 9] == 0xb4,
          "26.1 original anchor follows blob");
    Check((callAt + 3 - blobStart) % 4 == 0, "26.1 blob length 4-byte aligned");

    std::vector<uint32_t> starts;
    std::string walkError;
    Check(WalkInstructions(parsed.code, starts, walkError), "26.1 rewritten code walks", walkError);
    Check(starts.size() == 32, "26.1 instruction count grew by four");

    // Branch at fixture.branchPc (old target anchor) now enters the hook blob.
    const int32_t branchRel = ReadS2At(parsed.code, fixture.branchPc + 1);
    const int32_t branchTarget = static_cast<int32_t>(fixture.branchPc) + branchRel;
    Check(branchTarget == static_cast<int32_t>(fixture.anchorPc),
          "26.1 branch targets hook blob start");

    // tableswitch: padding preserved and targets remapped.
    Check(parsed.code[fixture.switchPc] == 0xaa, "26.1 tableswitch opcode intact");
    const size_t switchPad = (fixture.switchPc + 4u) & ~3u;
    Check(parsed.code[fixture.switchPc + 1] == 0x00 &&
          static_cast<size_t>(switchPad) == fixture.switchPc + 2,
          "26.1 tableswitch padding preserved");
    const int32_t defaultRel = ReadS4At(parsed.code, switchPad);
    const int32_t switchDefaultTarget = static_cast<int32_t>(fixture.switchPc) + defaultRel;
    Check(switchDefaultTarget == static_cast<int32_t>(fixture.anchorPc),
          "26.1 tableswitch default targets hook blob");
    const int32_t case0Rel = ReadS4At(parsed.code, switchPad + 12);
    const int32_t case0Target = static_cast<int32_t>(fixture.switchPc) + case0Rel;
    Check(case0Target == static_cast<int32_t>(fixture.returnPc + 8),
          "26.1 tableswitch case0 target shifted");
    const int32_t case1Rel = ReadS4At(parsed.code, switchPad + 16);
    const int32_t case1Target = static_cast<int32_t>(fixture.switchPc) + case1Rel;
    Check(case1Target == static_cast<int32_t>(fixture.newPc + 8),
          "26.1 tableswitch case1 target shifted");

    // Exception table remapped: end at anchor maps to hook start; handler shifted.
    Check(parsed.exceptions.size() == 1, "26.1 exception entry preserved");
    Check(parsed.exceptions[0].start == 0 &&
          parsed.exceptions[0].end == fixture.anchorPc &&
          parsed.exceptions[0].handler == fixture.returnPc + 8,
          "26.1 exception table remapped");

    const ParsedAttr* line = FindAttr(parsed, "LineNumberTable");
    Check(line != nullptr, "26.1 LineNumberTable preserved");
    {
        cfinject::detail::Reader lr(line->body.data(), line->body.size());
        uint16_t count = 0;
        Check(lr.u2(count) && count == 3, "26.1 LineNumberTable entry count");
        uint16_t s0 = 0, l0 = 0, s1 = 0, l1 = 0, s2 = 0, l2 = 0;
        Check(lr.u2(s0) && lr.u2(l0) && lr.u2(s1) && lr.u2(l1) && lr.u2(s2) && lr.u2(l2),
              "26.1 LineNumberTable entries parse");
        Check(s0 == 0 && l0 == 10, "26.1 first line entry unchanged");
        Check(s1 == fixture.anchorPc && l1 == 20, "26.1 anchor line entry moved to hook start");
        Check(s2 == fixture.returnPc + 8 && l2 == 30, "26.1 return line entry shifted");
    }

    const ParsedAttr* lvt = FindAttr(parsed, "LocalVariableTable");
    Check(lvt != nullptr, "26.1 LocalVariableTable preserved");
    {
        cfinject::detail::Reader vr(lvt->body.data(), lvt->body.size());
        uint16_t count = 0;
        Check(vr.u2(count) && count == 2, "26.1 LVT entry count");
        uint16_t s0 = 0, sp0 = 0, n0 = 0, d0 = 0, slot0 = 0;
        uint16_t s1 = 0, sp1 = 0, n1 = 0, d1 = 0, slot1 = 0;
        Check(vr.u2(s0) && vr.u2(sp0) && vr.u2(n0) && vr.u2(d0) && vr.u2(slot0) &&
              vr.u2(s1) && vr.u2(sp1) && vr.u2(n1) && vr.u2(d1) && vr.u2(slot1),
              "26.1 LVT entries parse");
        Check(s0 == 0 && sp0 == fixture.anchorPc, "26.1 first LVT range preserved");
        Check(s1 == fixture.anchorPc && sp1 == (fixture.newPc + 8) - fixture.anchorPc,
              "26.1 second LVT range shifted with new instruction");
    }

    const ParsedAttr* smt = FindAttr(parsed, "StackMapTable");
    Check(smt != nullptr, "26.1 StackMapTable preserved");
    {
        cfinject::detail::Reader sr(smt->body.data(), smt->body.size());
        uint16_t entries = 0;
        Check(sr.u2(entries) && entries == 2, "26.1 stack map entries preserved");
        uint8_t tag1 = 0; uint16_t delta1 = 0, nl1 = 0, ns1 = 0;
        Check(sr.u1(tag1) && tag1 == 255, "26.1 first stack map frame full_frame");
        Check(sr.u2(delta1) && delta1 == fixture.anchorPc, "26.1 first frame moved to hook start");
        Check(sr.u2(nl1) && sr.u2(ns1), "26.1 first frame locals/stack");
        uint8_t tag2 = 0, vtag = 0; uint16_t delta2 = 0, nl2 = 0, uninit = 0, ns2 = 0;
        Check(sr.u1(tag2) && tag2 == 255, "26.1 second stack map frame full_frame");
        Check(sr.u2(delta2), "26.1 second frame delta");
        // Frame absolute offset = anchorPc + delta2 + 1; must be newPc + 8.
        Check(fixture.anchorPc + delta2 + 1 == fixture.newPc + 8,
              "26.1 second frame moved with new instruction");
        Check(sr.u2(nl2) && nl2 == 1, "26.1 second frame one local");
        Check(sr.u1(vtag) && vtag == 8, "26.1 tag 8 uninitialized preserved");
        Check(sr.u2(uninit) && uninit == fixture.newPc + 8,
              "26.1 tag 8 uninitialized offset relocated");
        Check(sr.u2(ns2) && ns2 == 0, "26.1 second frame stack empty");
        Check(sr.at == smt->body.size(), "26.1 stack map consumed exactly");
    }

    const render_frame_bc::RewriteResult again = render_frame_bc::InjectModernRenderLevel(
        res.bytes.data(), res.bytes.size(), { "renderLevel" });
    Check(again.ok && !again.changed && again.alreadyInjected,
          "26.1 second rewrite is idempotent", again.error);
    Check(again.bytes == res.bytes, "26.1 idempotent bytes unchanged");

    const Fixture261 broken = BuildRenderLevel261(true);
    const render_frame_bc::RewriteResult malformed = render_frame_bc::InjectModernRenderLevel(
        broken.bytes.data(), broken.bytes.size(), { "renderLevel" });
    Check(!malformed.ok, "26.1 malformed anchor rejected");
    Check(!malformed.error.empty(), "26.1 malformed anchor reports error");
}

static void TestLegacyModern121() {
    const Fixture121 fixture = BuildRenderLevel121();
    const render_frame_bc::RewriteResult res = render_frame_bc::InjectLegacyModernFrame(
        fixture.bytes.data(), fixture.bytes.size(), { "renderLevel" });
    Check(res.ok && res.changed, "1.21 renderLevel rewritten", res.error);
    Check(res.matchedMethods == 1 && res.injectedMethods == 1, "1.21 one method injected");

    ParsedCode parsed;
    std::vector<cfinject::detail::CpEntry> cp;
    Check(ExtractFirstCode(res.bytes, parsed, cp), "1.21 code attribute parsed");
    Check(parsed.maxStack >= 2, "1.21 max_stack bumped to at least 2");
    std::vector<size_t> calls;
    Check(CodeHasInvokeStaticTo(parsed.code, cp, "lc/aoko/RenderFrameHook",
                                "onLegacyModernFrame",
                                "(Ljava/lang/Object;Ljava/lang/Object;)V", &calls),
          "1.21 invokestatic callback present");
    Check(calls.size() == 2, "1.21 hook inserted before every return");
    // Blob before each return: aload_0 aload_1 invokestatic nop nop nop (8 bytes).
    for (size_t i = 0; i < calls.size(); ++i) {
        const size_t callAt = calls[i];
        Check(callAt >= 2, "1.21 callback load prefix present");
        const size_t blobStart = callAt - 2;
        Check(parsed.code[blobStart] == 0x2a && parsed.code[blobStart + 1] == 0x2b,
              "1.21 aload_0/aload_1 prefix");
        Check(parsed.code[callAt + 3] == 0x00 && parsed.code[callAt + 4] == 0x00 &&
              parsed.code[callAt + 5] == 0x00,
              "1.21 three-nop padding to 8 bytes");
        Check(parsed.code[callAt + 6] == 0xb1, "1.21 original return follows hook");
        Check((callAt + 6 - blobStart) % 4 == 0, "1.21 blob length 4-byte aligned");
    }
    Check(parsed.code[4] == 0x2a && parsed.code[12] == 0xb1,
          "1.21 first return hooked at offset 4");
    // return1 hook blob at 4..11, return at 12, nop at 13, return2 hook blob at 14..21,
    // return2 at 22; branch target (return2 old pc 6) maps to hook blob at 14.
    const int32_t branchRel = ReadS2At(parsed.code, fixture.branchPc + 1);
    const int32_t branchTarget = static_cast<int32_t>(fixture.branchPc) + branchRel;
    Check(branchTarget == 14, "1.21 branch target remapped to return2 hook blob");
    Check(parsed.code[14] == 0x2a && parsed.code[22] == 0xb1,
          "1.21 second return hooked");

    std::vector<uint32_t> starts;
    std::string walkError;
    Check(WalkInstructions(parsed.code, starts, walkError), "1.21 rewritten code walks", walkError);

    const render_frame_bc::RewriteResult again = render_frame_bc::InjectLegacyModernFrame(
        res.bytes.data(), res.bytes.size(), { "renderLevel" });
    Check(again.ok && !again.changed && again.alreadyInjected,
          "1.21 second rewrite is idempotent", again.error);
    Check(again.bytes == res.bytes, "1.21 idempotent bytes unchanged");

    // Wrong name / descriptor rejection.
    Check(!render_frame_bc::InjectLegacyModernFrame(
              fixture.bytes.data(), fixture.bytes.size(), { "otherMethod" }).ok,
          "1.21 wrong method name rejected");

    // Method with no return instruction.
    CpBuilder cp2;
    const uint16_t thisClass = cp2.Class("net/minecraft/client/renderer/GameRenderer");
    const uint16_t superClass = cp2.Class("java/lang/Object");
    const uint16_t codeName = cp2.Utf8("Code");
    const uint16_t methodName = cp2.Utf8("renderLevel");
    const uint16_t methodDesc = cp2.Utf8("(Lnet/minecraft/client/DeltaTracker;)V");
    MethodBuilder noReturn;
    noReturn.name = methodName;
    noReturn.desc = methodDesc;
    noReturn.maxStack = 1;
    noReturn.maxLocals = 2;
    U1(noReturn.code, 0x00); // nop, no return
    const std::vector<unsigned char> noReturnClass =
        BuildClass(cp2, thisClass, superClass, codeName, noReturn);
    const render_frame_bc::RewriteResult noReturnRes =
        render_frame_bc::InjectLegacyModernFrame(noReturnClass.data(),
                                                 noReturnClass.size(),
                                                 { "renderLevel" });
    Check(!noReturnRes.ok, "1.21 method without return rejected");
}

static void TestLegacy189() {
    const Fixture189 fixture = BuildLegacyCamera189();
    const render_frame_bc::RewriteResult res = render_frame_bc::InjectLegacyCameraSetup(
        fixture.bytes.data(), fixture.bytes.size(),
        { "setupCameraTransform", "func_78479_a", "a" });
    Check(res.ok && res.changed, "1.8.9 setupCameraTransform rewritten", res.error);
    Check(res.matchedMethods == 1 && res.injectedMethods == 1, "1.8.9 one method injected");

    ParsedCode parsed;
    std::vector<cfinject::detail::CpEntry> cp;
    Check(ExtractFirstCode(res.bytes, parsed, cp), "1.8.9 code attribute parsed");
    Check(parsed.maxStack >= 1, "1.8.9 max_stack bumped to at least 1");
    std::vector<size_t> calls;
    Check(CodeHasInvokeStaticTo(parsed.code, cp, "lc/aoko/RenderFrameHook",
                                "onLegacyCameraSetup", "(F)V", &calls),
          "1.8.9 invokestatic callback present");
    Check(calls.size() == 2, "1.8.9 hook inserted before every return");
    for (size_t i = 0; i < calls.size(); ++i) {
        const size_t callAt = calls[i];
        Check(callAt >= 1 && parsed.code[callAt - 1] == 0x23,
              "1.8.9 fload_1 prefix present");
        const size_t blobStart = callAt - 1;
        Check(parsed.code[callAt + 3] == 0xb1, "1.8.9 original return follows 4-byte blob");
        Check((callAt + 3 - blobStart) % 4 == 0, "1.8.9 blob length 4-byte aligned");
    }
    Check(parsed.code[4] == 0x23 && parsed.code[8] == 0xb1,
          "1.8.9 first return hooked at offset 4");
    // Clobber: blob 4 bytes at 4..7, return at 8, nop at 9, return2 hook at 10..13,
    // return2 at 14; branch target old pc 6 maps to hook blob at 10.
    Check(parsed.code[10] == 0x23 && parsed.code[14] == 0xb1,
          "1.8.9 second return hooked");
    const int32_t branchRel = ReadS2At(parsed.code, fixture.branchPc + 1);
    const int32_t branchTarget = static_cast<int32_t>(fixture.branchPc) + branchRel;
    Check(branchTarget == 10, "1.8.9 branch target remapped to return2 hook blob");

    std::vector<uint32_t> starts;
    std::string walkError;
    Check(WalkInstructions(parsed.code, starts, walkError), "1.8.9 rewritten code walks", walkError);

    const render_frame_bc::RewriteResult again = render_frame_bc::InjectLegacyCameraSetup(
        res.bytes.data(), res.bytes.size(),
        { "setupCameraTransform", "func_78479_a", "a" });
    Check(again.ok && !again.changed && again.alreadyInjected,
          "1.8.9 second rewrite is idempotent", again.error);
    Check(again.bytes == res.bytes, "1.8.9 idempotent bytes unchanged");

    // Wrong method name / wrong descriptor rejected.
    Check(!render_frame_bc::InjectLegacyCameraSetup(
              fixture.bytes.data(), fixture.bytes.size(), { "orientCamera" }).ok,
          "1.8.9 wrong method name rejected");

    CpBuilder cp2;
    const uint16_t thisClass = cp2.Class("net/minecraft/client/renderer/EntityRenderer");
    const uint16_t superClass = cp2.Class("java/lang/Object");
    const uint16_t codeName = cp2.Utf8("Code");
    const uint16_t methodName = cp2.Utf8("setupCameraTransform");
    const uint16_t methodDesc = cp2.Utf8("(F)V");
    MethodBuilder wrongDesc;
    wrongDesc.name = methodName;
    wrongDesc.desc = methodDesc;
    wrongDesc.maxStack = 1;
    wrongDesc.maxLocals = 2;
    U1(wrongDesc.code, 0xb1);
    const std::vector<unsigned char> wrongDescClass =
        BuildClass(cp2, thisClass, superClass, codeName, wrongDesc);
    Check(!render_frame_bc::InjectLegacyCameraSetup(
              wrongDescClass.data(), wrongDescClass.size(), { "setupCameraTransform" }).ok,
          "1.8.9 wrong descriptor rejected");
}

static void TestMalformedAndUnknownOpcodes() {
    // Reserved/unknown opcode aborts the rewrite rather than producing bad code.
    const std::vector<unsigned char> badOpcode = BuildBadOpcodeFixture();
    const render_frame_bc::RewriteResult res = render_frame_bc::InjectLegacyModernFrame(
        badOpcode.data(), badOpcode.size(), { "renderLevel" });
    Check(!res.ok, "unknown opcode rejected");
    Check(!res.error.empty(), "unknown opcode reports error");

    // Truncated / non-class input is rejected.
    const unsigned char junk[] = { 0xca, 0xfe, 0xba, 0xbe, 0x00 };
    const render_frame_bc::RewriteResult junkRes = render_frame_bc::InjectModernRenderLevel(
        junk, sizeof(junk), {});
    Check(!junkRes.ok, "truncated class rejected");
}

static void TestModern263MixinSpacedAnchor() {
    // Simulate a Fabric Mixin inserting benign instructions between
    // `getfield levelProjectionMatrixBuffer` / `getBuffer(Matrix4f)` and
    // between `getBuffer(Matrix4f)` / `RenderSystem.setProjectionMatrix`.
    CpBuilder cp;
    const uint16_t thisClass = cp.Class("net/minecraft/client/renderer/GameRenderer");
    const uint16_t superClass = cp.Class("java/lang/Object");
    const uint16_t codeName = cp.Utf8("Code");
    const uint16_t methodName = cp.Utf8("renderLevel");
    const uint16_t methodDesc = cp.Utf8("()V");
    const uint16_t projBufClass = cp.Class("net/minecraft/client/renderer/ProjectionMatrixBuffer");
    const uint16_t projBufField = cp.Fieldref(
        thisClass, "levelProjectionMatrixBuffer",
        "Lnet/minecraft/client/renderer/ProjectionMatrixBuffer;");
    const uint16_t matrixClass = cp.Class("org/joml/Matrix4f");
    const uint16_t matrixCtor = cp.Methodref(matrixClass, "<init>", "(Lorg/joml/Matrix4fc;)V");
    const uint16_t camStateClass = cp.Class(
        "net/minecraft/client/renderer/state/level/CameraRenderState");
    const uint16_t camProjField = cp.Fieldref(
        camStateClass, "projectionMatrix", "Lorg/joml/Matrix4f;");
    const uint16_t getBuffer = cp.Methodref(
        projBufClass, "getBuffer",
        "(Lorg/joml/Matrix4f;)Lcom/mojang/blaze3d/buffers/GpuBufferSlice;");
    const uint16_t projTypeClass = cp.Class("com/mojang/blaze3d/ProjectionType");
    const uint16_t perspectiveField = cp.Fieldref(
        projTypeClass, "PERSPECTIVE", "Lcom/mojang/blaze3d/ProjectionType;");
    const uint16_t rsClass = cp.Class("com/mojang/blaze3d/systems/RenderSystem");
    const uint16_t setProjection = cp.Methodref(
        rsClass, "setProjectionMatrix",
        "(Lcom/mojang/blaze3d/buffers/GpuBufferSlice;Lcom/mojang/blaze3d/ProjectionType;)V");
    const uint16_t levelStateClass = cp.Class(
        "net/minecraft/client/renderer/state/level/LevelRenderState");
    const uint16_t partialField = cp.Fieldref(levelStateClass, "worldPartialTicks", "F");

    std::vector<unsigned char> code;
    U1(code, 0x01);
    U1(code, 0x3a); U1(code, 5);
    U1(code, 0xbb); U2(code, matrixClass);
    U1(code, 0x59);
    U1(code, 0x19); U1(code, 5);
    U1(code, 0xb4); U2(code, camProjField);
    U1(code, 0xb7); U2(code, matrixCtor);
    U1(code, 0x3a); U1(code, 6);
    U1(code, 0x2a);
    U1(code, 0xb4); U2(code, partialField);
    U1(code, 0x38); U1(code, 8);
    U1(code, 0x2a);
    U1(code, 0xb4); U2(code, projBufField);
    U1(code, 0x00); // Mixin gap before aload proj
    U1(code, 0x19); U1(code, 6);
    U1(code, 0xb6); U2(code, getBuffer);
    U1(code, 0x00); U1(code, 0x00); // Mixin gap before setProjectionMatrix
    U1(code, 0xb2); U2(code, perspectiveField);
    U1(code, 0xb8); U2(code, setProjection);
    U1(code, 0xb1);

    MethodBuilder m;
    m.name = methodName;
    m.desc = methodDesc;
    m.maxStack = 3;
    m.maxLocals = 9;
    m.code = code;
    const std::vector<unsigned char> cls = BuildClass(cp, thisClass, superClass, codeName, m);
    const render_frame_bc::RewriteResult res =
        render_frame_bc::InjectModernRenderLevel(cls.data(), cls.size(), {});
    Check(res.ok && res.changed && res.injectedMethods == 1,
          "26.3 mixin-spaced anchor matches structurally", res.error);
}

int main() {
    TestHelperClass();
    TestModern263();
    TestModern263MixinSpacedAnchor();
    TestModern261Rich();
    TestLegacyModern121();
    TestLegacy189();
    TestMalformedAndUnknownOpcodes();
    std::printf("render_frame_bytecode_tests: all passed\n");
    return 0;
}
