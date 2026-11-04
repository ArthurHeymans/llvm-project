//===-- ARCShortenImmediates.cpp - Select canonical immediate forms --------===//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//===----------------------------------------------------------------------===//
#include "ARC.h"
#include "ARCInstrInfo.h"
#include "ARCSubtarget.h"
#include "llvm/ADT/StringMap.h"
#include "llvm/CodeGen/MachineFunctionPass.h"
#include "llvm/Support/MathExtras.h"
using namespace llvm;
namespace {
class ARCShortenImmediates : public MachineFunctionPass {
public:
  static char ID;
  ARCShortenImmediates() : MachineFunctionPass(ID) {}
  StringRef getPassName() const override { return "ARC shorten immediates"; }
  bool runOnMachineFunction(MachineFunction &MF) override {
    const auto &ST = MF.getSubtarget<ARCSubtarget>();
    if (!ST.isARCompact())
      return false;
    const auto *TII = ST.getInstrInfo();
    StringMap<unsigned> Opcodes;
    for (unsigned I = 0; I < TII->getNumOpcodes(); ++I)
      Opcodes[TII->getName(I)] = I;
    bool Changed = false;
    for (auto &MBB : MF) {
      for (auto &MI : MBB) {
        StringRef Name = TII->getName(MI.getOpcode());
        std::string Alias;
        unsigned ImmOp = 0;
        bool Tie = false;
        if (MI.getOpcode() == ARC::MOV_rs12 || MI.getOpcode() == ARC::MOV_rlimm ||
            MI.getOpcode() == ARC::CMP_rlimm) {
          ImmOp = 1;
          if (!MI.getOperand(ImmOp).isImm())
            continue;
          int64_t V = static_cast<int32_t>(MI.getOperand(ImmOp).getImm());
          bool Move = MI.getOpcode() != ARC::CMP_rlimm;
          if (isUInt<6>(V))
            Alias = Move ? "MOV_ru6" : "CMP_ru6";
          else if (isInt<12>(V))
            Alias = Move ? "MOV_rs12" : "CMP_rs12";
        } else if (Name.ends_with("_rrlimm") || Name.ends_with("_rrs12")) {
          ImmOp = 2;
          if (!MI.getOperand(ImmOp).isImm())
            continue;
          int64_t V = static_cast<int32_t>(MI.getOperand(ImmOp).getImm());
          StringRef Stem = Name.drop_back(Name.ends_with("_rrlimm") ? 7 : 6);
          if (isUInt<6>(V))
            Alias = Stem.str() + "_rru6";
          else if (isInt<12>(V) && MI.getOperand(0).getReg() == MI.getOperand(1).getReg()) {
            Alias = Stem.str() + "_rrs12";
            Tie = true;
          }
        }
        auto It = Opcodes.find(Alias);
        if (Alias.empty() || It == Opcodes.end() || It->second == MI.getOpcode())
          continue;
        if (MI.getOperand(0).isReg() && MI.getOperand(0).isTied())
          MI.untieRegOperand(0);
        MI.setDesc(TII->get(It->second));
        MI.getOperand(ImmOp).setImm(static_cast<int32_t>(MI.getOperand(ImmOp).getImm()));
        if (Tie)
          MI.tieOperands(0, 1);
        Changed = true;
      }
    }
    return Changed;
  }
};
char ARCShortenImmediates::ID = 0;
} // namespace
FunctionPass *llvm::createARCShortenImmediatesPass() {
  return new ARCShortenImmediates();
}
