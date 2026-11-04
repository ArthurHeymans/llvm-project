//===-- ARCAsmBackend.cpp - ARC fixup application --------------------------===//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//===----------------------------------------------------------------------===//
#include "ARCFixupKinds.h"
#include "ARCMCTargetDesc.h"
#include "llvm/MC/MCAsmBackend.h"
#include "llvm/MC/MCAssembler.h"
#include "llvm/MC/MCContext.h"
#include "llvm/MC/MCELFObjectWriter.h"
#include "llvm/MC/MCObjectWriter.h"
#include "llvm/MC/MCSubtargetInfo.h"
#include "llvm/MC/MCValue.h"
#include "llvm/Support/Endian.h"
#include "llvm/Support/ErrorHandling.h"
#include "llvm/Support/MathExtras.h"
#include "llvm/Support/raw_ostream.h"

using namespace llvm;
namespace {
class ARCAsmBackend : public MCAsmBackend {
  uint8_t OSABI;
public:
  explicit ARCAsmBackend(uint8_t OSABI)
      : MCAsmBackend(llvm::endianness::little), OSABI(OSABI) {}
  std::unique_ptr<MCObjectTargetWriter> createObjectTargetWriter() const override {
    return createARCELFObjectWriter(OSABI);
  }
  MCFixupKindInfo getFixupKindInfo(MCFixupKind K) const override {
    if (K < FirstTargetFixupKind)
      return MCAsmBackend::getFixupKindInfo(K);
    static const MCFixupKindInfo Info[] = {
        {"fixup_arc_limm", 0, 32, 0},
        {"fixup_arc_s25h", 0, 32, 0},
        {"fixup_arc_s25w", 0, 32, 0},
        {"fixup_arc_s21h", 0, 32, 0},
        {"fixup_arc_s9h", 0, 32, 0}};
    assert(K < ARC::LastTargetFixupKind && "invalid ARC fixup");
    return Info[K - FirstTargetFixupKind];
  }
  std::optional<bool> evaluateFixup(const MCFragment &F, MCFixup &Fixup,
                                   MCValue &, uint64_t &Value) override {
    if (Fixup.isPCRel() && Fixup.getKind() >= ARC::fixup_arc_s25h &&
        Fixup.getKind() <= ARC::fixup_arc_s9h)
      Value = (Asm->getFragmentOffset(F) + Fixup.getOffset()) % 4;
    return {};
  }
  void applyFixup(const MCFragment &F, const MCFixup &Fixup,
                  const MCValue &Target, MutableArrayRef<char> Data,
                  uint64_t Value, bool IsResolved) override {
    if (!IsResolved) {
      Asm->getWriter().recordRelocation(F, Fixup, Target, Value);
      return; // ELF RELA carries the addend, not the instruction/data bytes.
    }
    unsigned K = Fixup.getKind();
    if (K == FK_NONE)
      return;
    unsigned Bytes = 4;
    bool MiddleEndian = K >= FirstTargetFixupKind;
    uint32_t Mask = 0xffffffff, Bits = static_cast<uint32_t>(Value);
    unsigned Width = 32, Alignment = 1;
    switch (K) {
    case FK_Data_1: Bytes = 1; Width = 8; break;
    case FK_Data_2: Bytes = 2; Width = 16; break;
    case FK_Data_4:
    case ARC::fixup_arc_limm: break;
    case FK_Data_8: Bytes = 8; Width = 64; break;
    case ARC::fixup_arc_s25h:
    case ARC::fixup_arc_s25w:
    case ARC::fixup_arc_s21h:
    case ARC::fixup_arc_s9h: {
      Width = K == ARC::fixup_arc_s9h ? 9 : K == ARC::fixup_arc_s21h ? 21 : 25;
      Alignment = K == ARC::fixup_arc_s25w ? 4 : 2;
      int64_t Signed = static_cast<int64_t>(Value);
      if (!isIntN(Width, Signed) || (Value & (Alignment - 1))) {
        getContext().reportError(SMLoc(), "ARC branch displacement out of range or misaligned");
        return;
      }
      if (K == ARC::fixup_arc_s9h) {
        Mask = 0x00fe8000;
        Bits = ((Value >> 1) & 127) << 17 | ((Value >> 8) & 1) << 15;
      } else {
        Mask = 0x07fcffc0;
        Bits = ((Value >> 2) & 511) << 18 | ((Value >> 11) & 1023) << 6;
        if (K != ARC::fixup_arc_s25w) {
          Mask |= 0x00020000;
          Bits |= ((Value >> 1) & 1) << 17;
        }
        if (Width == 25) {
          Mask |= 15;
          Bits |= (Value >> 21) & 15;
        }
      }
      break;
    }
    default:
      getContext().reportError(SMLoc(), "unsupported ARC fixup");
      return;
    }
    if (Alignment == 1 && Width < 64 && !isUIntN(Width, Value) &&
        !isIntN(Width, static_cast<int64_t>(Value))) {
      getContext().reportError(SMLoc(), "ARC fixup value does not fit its field");
      return;
    }
    unsigned Offset = Fixup.getOffset();
    if (Offset > Data.size() || Bytes > Data.size() - Offset) {
      getContext().reportError(SMLoc(), "ARC fixup exceeds fragment bounds");
      return;
    }
    if (!MiddleEndian) {
      for (unsigned I = 0; I < Bytes; ++I)
        Data[Offset + I] = static_cast<char>(Value >> (8 * I));
      return;
    }
    char *P = Data.data() + Offset;
    uint32_t Old = support::endian::read16le(P) << 16 |
                   support::endian::read16le(P + 2);
    uint32_t Result = (Old & ~Mask) | (Bits & Mask);
    support::endian::write16le(P, Result >> 16);
    support::endian::write16le(P + 2, Result);
  }
  bool writeNopData(raw_ostream &OS, uint64_t Count,
                    const MCSubtargetInfo *) const override {
    if (Count & 1)
      return false;
    while (Count) {
      OS.write("\xe0\x78", 2); // nop_s, not an ARCv2 instruction.
      Count -= 2;
    }
    return true;
  }
};
}
MCAsmBackend *llvm::createARCAsmBackend(const Target &, const MCSubtargetInfo &STI,
                                       const MCRegisterInfo &, const MCTargetOptions &) {
  if (!STI.getFeatureBits()[ARC::FeatureARCompact] ||
      !STI.getTargetTriple().isOSBinFormatELF())
    report_fatal_error("native ARC objects currently require little-endian ARC600 ELF");
  return new ARCAsmBackend(MCELFObjectTargetWriter::getOSABI(STI.getTargetTriple().getOS()));
}
