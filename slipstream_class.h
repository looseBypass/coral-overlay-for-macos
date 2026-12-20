#pragma once
#include <cstdint>
#include <string>
#include <vector>

// Generates JVM classfile bytes (version 50.0) for a zero-overhead GlPresenter wrapper:
//   public final class CoralSlipstreamPresenter implements dev.rdh.slipstream.GlPresenter {
//       private final GlPresenter d;
//       public CoralSlipstreamPresenter(GlPresenter d) { this.d = d; }
//       public static native void onPresent(int fbo, int w, int h);
//       public void presentFramebuffer(int fbo, int w, int h) { onPresent(fbo, w, h); d.presentFramebuffer(fbo, w, h); }
//       public void present(int tex, int w, int h) { d.present(tex, w, h); }
//       public void pace() { d.pace(); }
//       public void idle(long ns) { d.idle(ns); }
//       public void hide() { d.hide(); }
//       public void close() { d.close(); }
//   }
inline std::string SlipstreamPresenterClassBytes(const char* className = "CoralSlipstreamPresenter",
        const char* ifaceName = "dev/rdh/slipstream/GlPresenter") {
    std::string cp;
    uint16_t cpCount = 1;
    auto pushU1 = [](std::string& s, int v) { s += static_cast<char>(v & 0xFF); };
    auto pushU2 = [&](std::string& s, int v) { pushU1(s, v >> 8); pushU1(s, v); };
    auto pushU4 = [&](std::string& s, uint32_t v) { pushU2(s, static_cast<int>(v >> 16)); pushU2(s, static_cast<int>(v)); };

    auto addUtf = [&](const std::string& str) -> uint16_t {
        pushU1(cp, 1);
        pushU2(cp, static_cast<int>(str.size()));
        cp += str;
        return cpCount++;
    };
    auto addClass = [&](uint16_t nameIdx) -> uint16_t {
        pushU1(cp, 7);
        pushU2(cp, nameIdx);
        return cpCount++;
    };
    auto addNat = [&](uint16_t nameIdx, uint16_t descIdx) -> uint16_t {
        pushU1(cp, 12);
        pushU2(cp, nameIdx);
        pushU2(cp, descIdx);
        return cpCount++;
    };
    auto addRef = [&](int tag, uint16_t clsIdx, uint16_t natIdx) -> uint16_t {
        pushU1(cp, tag);
        pushU2(cp, clsIdx);
        pushU2(cp, natIdx);
        return cpCount++;
    };

    const std::string ifaceDesc = std::string("L") + ifaceName + ";";
    const uint16_t thisCls = addClass(addUtf(className));
    const uint16_t objCls = addClass(addUtf("java/lang/Object"));
    const uint16_t ifaceCls = addClass(addUtf(ifaceName));

    const uint16_t uCode = addUtf("Code");
    const uint16_t uInit = addUtf("<init>");
    const uint16_t uVoid = addUtf("()V");
    const uint16_t uCtorDesc = addUtf("(" + ifaceDesc + ")V");
    const uint16_t uFieldName = addUtf("d");
    const uint16_t uFieldDesc = addUtf(ifaceDesc);
    const uint16_t uOnPresent = addUtf("onPresent");
    const uint16_t uIII = addUtf("(III)V");
    const uint16_t uPresentFb = addUtf("presentFramebuffer");
    const uint16_t uPresent = addUtf("present");
    const uint16_t uPace = addUtf("pace");
    const uint16_t uIdle = addUtf("idle");
    const uint16_t uLongVoid = addUtf("(J)V");
    const uint16_t uHide = addUtf("hide");
    const uint16_t uClose = addUtf("close");

    const uint16_t objInit = addRef(10, objCls, addNat(uInit, uVoid));
    const uint16_t fieldRef = addRef(9, thisCls, addNat(uFieldName, uFieldDesc));
    const uint16_t onPresentRef = addRef(10, thisCls, addNat(uOnPresent, uIII));
    const uint16_t ifPresentFb = addRef(11, ifaceCls, addNat(uPresentFb, uIII));
    const uint16_t ifPresent = addRef(11, ifaceCls, addNat(uPresent, uIII));
    const uint16_t ifPace = addRef(11, ifaceCls, addNat(uPace, uVoid));
    const uint16_t ifIdle = addRef(11, ifaceCls, addNat(uIdle, uLongVoid));
    const uint16_t ifHide = addRef(11, ifaceCls, addNat(uHide, uVoid));
    const uint16_t ifClose = addRef(11, ifaceCls, addNat(uClose, uVoid));

    std::string out;
    pushU4(out, 0xCAFEBABEu);
    pushU2(out, 0);
    pushU2(out, 50); // Java 6 classfile (no StackMapTable required)
    pushU2(out, cpCount);
    out += cp;

    pushU2(out, 0x0031); // ACC_PUBLIC | ACC_FINAL | ACC_SUPER
    pushU2(out, thisCls);
    pushU2(out, objCls);
    pushU2(out, 1); // 1 interface
    pushU2(out, ifaceCls);

    // 1 field: private final GlPresenter d;
    pushU2(out, 1);
    pushU2(out, 0x0012); // ACC_PRIVATE | ACC_FINAL
    pushU2(out, uFieldName);
    pushU2(out, uFieldDesc);
    pushU2(out, 0);

    auto addMethod = [&](uint16_t access, uint16_t nameIdx, uint16_t descIdx, uint16_t maxStack, uint16_t maxLocals,
            const std::vector<int>& code) {
        pushU2(out, access);
        pushU2(out, nameIdx);
        pushU2(out, descIdx);
        if (code.empty()) {
            pushU2(out, 0);
            return;
        }
        pushU2(out, 1); // 1 attribute: Code
        pushU2(out, uCode);
        pushU4(out, static_cast<uint32_t>(12 + code.size()));
        pushU2(out, maxStack);
        pushU2(out, maxLocals);
        pushU4(out, static_cast<uint32_t>(code.size()));
        for (int b : code) pushU1(out, b);
        pushU2(out, 0); // exception_table_length
        pushU2(out, 0); // attributes_count
    };

    pushU2(out, 8); // 8 methods
    // 1. <init>(GlPresenter)V
    addMethod(0x0001, uInit, uCtorDesc, 2, 2, {
        0x2A, 0xB7, objInit >> 8, objInit & 0xFF,
        0x2A, 0x2B, 0xB5, fieldRef >> 8, fieldRef & 0xFF,
        0xB1
    });
    // 2. public static native void onPresent(int, int, int)
    addMethod(0x0109, uOnPresent, uIII, 0, 0, {});
    // 3. presentFramebuffer(int, int, int)
    addMethod(0x0001, uPresentFb, uIII, 4, 4, {
        0x1B, 0x1C, 0x1D, 0xB8, onPresentRef >> 8, onPresentRef & 0xFF,
        0x2A, 0xB4, fieldRef >> 8, fieldRef & 0xFF,
        0x1B, 0x1C, 0x1D, 0xB9, ifPresentFb >> 8, ifPresentFb & 0xFF, 4, 0,
        0xB1
    });
    // 4. present(int, int, int)
    addMethod(0x0001, uPresent, uIII, 4, 4, {
        0x2A, 0xB4, fieldRef >> 8, fieldRef & 0xFF,
        0x1B, 0x1C, 0x1D, 0xB9, ifPresent >> 8, ifPresent & 0xFF, 4, 0,
        0xB1
    });
    // 5. pace()
    addMethod(0x0001, uPace, uVoid, 1, 1, {
        0x2A, 0xB4, fieldRef >> 8, fieldRef & 0xFF,
        0xB9, ifPace >> 8, ifPace & 0xFF, 1, 0,
        0xB1
    });
    // 6. idle(long)
    addMethod(0x0001, uIdle, uLongVoid, 3, 3, {
        0x2A, 0xB4, fieldRef >> 8, fieldRef & 0xFF,
        0x1F, 0xB9, ifIdle >> 8, ifIdle & 0xFF, 3, 0,
        0xB1
    });
    // 7. hide()
    addMethod(0x0001, uHide, uVoid, 1, 1, {
        0x2A, 0xB4, fieldRef >> 8, fieldRef & 0xFF,
        0xB9, ifHide >> 8, ifHide & 0xFF, 1, 0,
        0xB1
    });
    // 8. close()
    addMethod(0x0001, uClose, uVoid, 1, 1, {
        0x2A, 0xB4, fieldRef >> 8, fieldRef & 0xFF,
        0xB9, ifClose >> 8, ifClose & 0xFF, 1, 0,
        0xB1
    });

    pushU2(out, 0); // class attributes_count
    return out;
}
