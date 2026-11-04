//===-- ARCFixupKinds.h - ARC fixups -----------------------------*- C++ -*-===//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//===----------------------------------------------------------------------===//
#ifndef LLVM_LIB_TARGET_ARC_MCTARGETDESC_ARCFIXUPKINDS_H
#define LLVM_LIB_TARGET_ARC_MCTARGETDESC_ARCFIXUPKINDS_H
#include "llvm/MC/MCFixup.h"
namespace llvm::ARC {
enum Fixups {
  fixup_arc_limm = FirstTargetFixupKind,
  fixup_arc_s25h,
  fixup_arc_s25w,
  fixup_arc_s21h,
  fixup_arc_s9h,
  LastTargetFixupKind,
  NumTargetFixupKinds = LastTargetFixupKind - FirstTargetFixupKind
};
}
#endif
