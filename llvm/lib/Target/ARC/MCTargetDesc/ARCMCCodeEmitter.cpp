//===-- ARCMCCodeEmitter.cpp - ARC instruction encoding --------------------===//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//===----------------------------------------------------------------------===//
#include "ARCFixupKinds.h"
#include "ARCMCTargetDesc.h"
#include "llvm/MC/MCCodeEmitter.h"
#include "llvm/MC/MCContext.h"
#include "llvm/MC/MCExpr.h"
#include "llvm/MC/MCFixup.h"
#include "llvm/MC/MCInst.h"
#include "llvm/MC/MCInstrInfo.h"
#include "llvm/MC/MCRegisterInfo.h"
#include "llvm/MC/MCSubtargetInfo.h"
#include "llvm/Support/ErrorHandling.h"
#include "llvm/Support/MathExtras.h"

using namespace llvm;
namespace {
class ARCMCCodeEmitter : public MCCodeEmitter {
  const MCInstrInfo &MII;
  MCContext &Ctx;

  uint64_t limm(const MCInst &MI, const MCOperand &Op,
                SmallVectorImpl<MCFixup> &Fixups) const {
    if (Op.isImm()) {
      if (!isUInt<32>(static_cast<uint64_t>(Op.getImm())) &&
          !isInt<32>(Op.getImm()))
        Ctx.reportError(MI.getLoc(), "long immediate does not fit 32 bits");
      return static_cast<uint32_t>(Op.getImm());
    }
    if (!Op.isExpr()) {
      Ctx.reportError(MI.getLoc(), "expected a long immediate");
      return 0;
    }
    unsigned Offset = MII.get(MI.getOpcode()).getSize() == 6 ? 2 : 4;
    Fixups.push_back(MCFixup::create(Offset, Op.getExpr(), ARC::fixup_arc_limm));
    return 0;
  }

public:
  ARCMCCodeEmitter(const MCInstrInfo &MII, MCContext &Ctx) : MII(MII), Ctx(Ctx) {}
  uint64_t getBinaryCodeForInstr(const MCInst &, SmallVectorImpl<MCFixup> &,
                                const MCSubtargetInfo &) const;
  uint64_t getMachineOpValue(const MCInst &MI, const MCOperand &Op,
                            SmallVectorImpl<MCFixup> &Fixups,
                            const MCSubtargetInfo &) const {
    if (Op.isReg())
      return Ctx.getRegisterInfo()->getEncodingValue(Op.getReg());
    if (Op.isImm()) {
      if (MII.get(MI.getOpcode()).getSize() == 8)
        return limm(MI, Op, Fixups);
      return static_cast<uint32_t>(Op.getImm());
    }
    if (MII.get(MI.getOpcode()).getSize() != 8 &&
        MII.get(MI.getOpcode()).getSize() != 6) {
      Ctx.reportError(MI.getLoc(), "symbolic operand requires a long immediate");
      return 0;
    }
    return limm(MI, Op, Fixups);
  }
  uint64_t getCompactRegEncoding(const MCInst &MI, unsigned N,
                                SmallVectorImpl<MCFixup> &,
                                const MCSubtargetInfo &) const {
    unsigned R = Ctx.getRegisterInfo()->getEncodingValue(MI.getOperand(N).getReg());
    if (R > 3 && (R < 12 || R > 15))
      Ctx.reportError(MI.getLoc(), "register has no reduced encoding");
    return R & 7;
  }
  uint64_t getMemS9Encoding(const MCInst &MI, unsigned N,
                           SmallVectorImpl<MCFixup> &Fixups,
                           const MCSubtargetInfo &STI) const {
    const MCOperand &Offset = MI.getOperand(N + 1);
    if (!Offset.isImm() || !isInt<9>(Offset.getImm())) {
      Ctx.reportError(MI.getLoc(), "memory offset does not fit signed 9 bits");
      return 0;
    }
    return (getMachineOpValue(MI, MI.getOperand(N), Fixups, STI) << 9) |
           (static_cast<uint64_t>(Offset.getImm()) & 511);
  }
  uint64_t getMemLImmEncoding(const MCInst &MI, unsigned N,
                             SmallVectorImpl<MCFixup> &Fixups,
                             const MCSubtargetInfo &STI) const {
    return (getMachineOpValue(MI, MI.getOperand(N), Fixups, STI) << 32) |
           limm(MI, MI.getOperand(N + 1), Fixups);
  }
  uint64_t getAbsoluteMemEncoding(const MCInst &MI, unsigned N,
                                 SmallVectorImpl<MCFixup> &Fixups,
                                 const MCSubtargetInfo &) const {
    const MCOperand &Base = MI.getOperand(N), &Offset = MI.getOperand(N + 1);
    if (!Offset.isImm()) {
      Ctx.reportError(MI.getLoc(), "absolute memory offset must be constant");
      return 0;
    }
    if (Base.isImm())
      return static_cast<uint32_t>(Base.getImm()) +
             static_cast<uint32_t>(Offset.getImm());
    if (!Base.isExpr()) {
      Ctx.reportError(MI.getLoc(), "absolute memory base must be an expression");
      return 0;
    }
    const MCExpr *Expr = Base.getExpr();
    if (Offset.getImm())
      Expr = MCBinaryExpr::createAdd(Expr, MCConstantExpr::create(Offset.getImm(), Ctx), Ctx);
    return limm(MI, MCOperand::createExpr(Expr), Fixups);
  }
  uint64_t getBranchEncoding(const MCInst &MI, unsigned N,
                            SmallVectorImpl<MCFixup> &Fixups,
                            const MCSubtargetInfo &) const {
    MCFixupKind Kind;
    switch (MI.getOpcode()) {
    case ARC::BR: Kind = ARC::fixup_arc_s25h; break;
    case ARC::BL: Kind = ARC::fixup_arc_s25w; break;
    case ARC::Bcc: Kind = ARC::fixup_arc_s21h; break;
    case ARC::BRcc_rr:
    case ARC::BRcc_ru6: Kind = ARC::fixup_arc_s9h; break;
    default:
      Ctx.reportError(MI.getLoc(), "unsupported compact branch encoding");
      return 0;
    }
    const MCOperand &Op = MI.getOperand(N);
    const MCExpr *Expr;
    if (Op.isImm())
      Expr = MCConstantExpr::create(Op.getImm(), Ctx);
    else if (Op.isExpr())
      Expr = Op.getExpr();
    else {
      Ctx.reportError(MI.getLoc(), "invalid branch target");
      return 0;
    }
    // Constant displacement probes need the same validation/scattering as
    // symbol references. A constant here is PC-relative, not an absolute PC.
    Fixups.push_back(MCFixup::create(0, Expr, Kind, Op.isExpr()));
    return 0;
  }
  void encodeInstruction(const MCInst &MI, SmallVectorImpl<char> &CB,
                         SmallVectorImpl<MCFixup> &Fixups,
                         const MCSubtargetInfo &STI) const override {
    if (!STI.getFeatureBits()[ARC::FeatureARCompact]) {
      Ctx.reportError(MI.getLoc(), "native ARC objects currently require ARC600");
      return;
    }
    unsigned Size = MII.get(MI.getOpcode()).getSize();
    // The legacy compact decoder descriptions include incomplete encodings.
    // Only these compact instructions are emitted by this compiler port.
    if (MII.get(MI.getOpcode()).isPseudo() ||
        (Size == 2 && MI.getOpcode() != ARC::J_S_BLINK &&
         MI.getOpcode() != ARC::PUSH_S_BLINK && MI.getOpcode() != ARC::POP_S_BLINK &&
         MI.getOpcode() != ARC::GEN_NOP_S) ||
        (Size != 2 && Size != 4 && Size != 8)) {
      Ctx.reportError(MI.getLoc(), "unsupported ARC instruction encoding");
      return;
    }
    uint64_t Bits = getBinaryCodeForInstr(MI, Fixups, STI);
    auto Half = [&](uint16_t V) {
      CB.push_back(static_cast<char>(V));
      CB.push_back(static_cast<char>(V >> 8));
    };
    auto Word = [&](uint32_t V) { Half(V >> 16); Half(V); };
    if (Size == 2)
      Half(Bits);
    else {
      Word(Bits);
      if (Size == 8)
        Word(Bits >> 32);
    }
  }
};
#include "ARCGenMCCodeEmitter.inc"
} // namespace
MCCodeEmitter *llvm::createARCMCCodeEmitter(const MCInstrInfo &MII, MCContext &Ctx) {
  return new ARCMCCodeEmitter(MII, Ctx);
}
