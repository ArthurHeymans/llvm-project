//===-- ARCELFObjectWriter.cpp - ARC ELF relocations -----------------------===//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//===----------------------------------------------------------------------===//
#include "ARCFixupKinds.h"
#include "ARCMCTargetDesc.h"
#include "llvm/BinaryFormat/ELF.h"
#include "llvm/MC/MCELFObjectWriter.h"
#include "llvm/MC/MCFixup.h"
#include "llvm/Support/ErrorHandling.h"

using namespace llvm;
namespace {
class ARCELFObjectWriter : public MCELFObjectTargetWriter {
public:
  explicit ARCELFObjectWriter(uint8_t OSABI)
      : MCELFObjectTargetWriter(false, OSABI, ELF::EM_ARC_COMPACT, true) {}
  unsigned getRelocType(const MCFixup &Fixup, const MCValue &,
                        bool PCRel) const override {
    if (PCRel) {
      switch (Fixup.getKind()) {
      case FK_Data_4: return ELF::R_ARC_32_PCREL;
      case ARC::fixup_arc_s25h: return ELF::R_ARC_S25H_PCREL;
      case ARC::fixup_arc_s25w: return ELF::R_ARC_S25W_PCREL;
      case ARC::fixup_arc_s21h: return ELF::R_ARC_S21H_PCREL;
      case ARC::fixup_arc_s9h: return ELF::R_ARC_S9H_PCREL;
      default: report_fatal_error("unsupported ARC PC-relative relocation");
      }
    }
    switch (Fixup.getKind()) {
    case FK_Data_1: return ELF::R_ARC_8;
    case FK_Data_2: return ELF::R_ARC_16;
    case FK_Data_4: return ELF::R_ARC_32;
    case FK_Data_8: return ELF::R_ARC_64;
    case ARC::fixup_arc_limm: return ELF::R_ARC_32_ME;
    default: report_fatal_error("unsupported ARC absolute relocation");
    }
  }
};
} // namespace
std::unique_ptr<MCObjectTargetWriter>
llvm::createARCELFObjectWriter(uint8_t OSABI) {
  return std::make_unique<ARCELFObjectWriter>(OSABI);
}
