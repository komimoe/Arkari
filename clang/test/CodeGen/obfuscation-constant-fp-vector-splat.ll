; REQUIRES: x86-registered-target
; RUN: rm -rf %t && split-file %s %t
; RUN: %clang_cc1 -triple x86_64-unknown-linux-gnu -Wno-override-module -O0 \
; RUN:   -mllvm -irobf-cfe -mllvm -level-cfe=0 -emit-llvm -o %t/cfe0.ll %t/x86.ll
; RUN: FileCheck %s --check-prefix=IR --input-file=%t/cfe0.ll
; RUN: %clang_cc1 -triple x86_64-unknown-linux-gnu -Wno-override-module -O0 \
; RUN:   -mllvm -irobf-cfe -mllvm -level-cfe=3 -mllvm -irobf-cse -emit-llvm -o %t/cfe3.ll %t/x86.ll
; RUN: FileCheck %s --check-prefix=IR --check-prefix=NOSTR --input-file=%t/cfe3.ll
; RUN: %clang_cc1 -triple x86_64-unknown-linux-gnu -Wno-override-module -O0 \
; RUN:   -mllvm -irobf-cfe -mllvm -level-cfe=3 -mllvm -irobf-cse -S -o %t/x64.s %t/x86.ll
; RUN: FileCheck %s --check-prefix=ASM --input-file=%t/x64.s
; RUN: %clang_cc1 -triple i686-unknown-linux-gnu -Wno-override-module -O0 \
; RUN:   -mllvm -irobf-cfe -mllvm -level-cfe=3 -mllvm -irobf-cse -S -o %t/x86.s %t/x86.ll
; RUN: FileCheck %s --check-prefix=ASM --input-file=%t/x86.s
; RUN: %clang_cc1 -triple x86_64-unknown-linux-gnu -Wno-override-module -O0 \
; RUN:   -mllvm -irobf-cfe -mllvm -level-cfe=3 -emit-llvm -o %t/skip.ll %t/skip_in.ll
; RUN: FileCheck %s --check-prefix=SKIP --input-file=%t/skip.ll

; IR-NOT: internal constant {{.*}}sub (
; IR-NOT: internal constant {{.*}}bitcast (
; NOSTR-NOT: goron_decrypt_string
; IR-DAG: internal constant <4 x i32>
; IR-DAG: internal constant <2 x i64>
; IR-DAG: internal constant <8 x i32>
; IR-DAG: internal constant <4 x i16>
; IR-DAG: internal constant i32

; ASM-LABEL: vec4_float_dedup:
; ASM-LABEL: vec2_double:
; ASM-LABEL: vec8_float:
; ASM-LABEL: vec4_half:
; ASM-LABEL: scalar_float:

;--- x86.ll
define <4 x float> @vec4_float_dedup(<4 x float> %a) {
; IR-LABEL: define <4 x float> @vec4_float_dedup(
; IR: alloca <4 x float>
; IR: load volatile <4 x i32>, ptr
; IR: bitcast <4 x i32> {{.*}} to <4 x float>
  %b = fadd <4 x float> %a, splat (float 1.500000e+00)
  %c = fmul <4 x float> %b, splat (float 1.500000e+00)
  %d = fadd <4 x float> %c, splat (float 0x7FF0000000000000)
  ret <4 x float> %d
}

define <2 x double> @vec2_double(<2 x double> %a) {
; IR-LABEL: define <2 x double> @vec2_double(
; IR: load volatile <2 x i64>, ptr
; IR: bitcast <2 x i64> {{.*}} to <2 x double>
  %b = fadd <2 x double> %a, splat (double -0.000000e+00)
  ret <2 x double> %b
}

define <8 x float> @vec8_float(<8 x float> %a) {
; IR-LABEL: define <8 x float> @vec8_float(
; IR: load volatile <8 x i32>, ptr
; IR: bitcast <8 x i32> {{.*}} to <8 x float>
  %b = fadd <8 x float> %a, splat (float 2.500000e+00)
  ret <8 x float> %b
}

define void @vec4_half(ptr %p) {
; IR-LABEL: define void @vec4_half(
; IR: load volatile <4 x i16>, ptr
; IR: bitcast <4 x i16> {{.*}} to <4 x half>
  %a = load <4 x half>, ptr %p, align 8
  %b = fadd <4 x half> %a, splat (half 0xH3E00)
  store <4 x half> %b, ptr %p, align 8
  ret void
}

define float @scalar_float(float %x) {
; IR-LABEL: define float @scalar_float(
; IR: load volatile i32, ptr
; IR: bitcast i32 {{.*}} to float
  %r = fadd float %x, 3.250000e+00
  ret float %r
}

;--- skip_in.ll
define <vscale x 4 x float> @scalable_fp_dedup(<vscale x 4 x float> %a) {
; SKIP-LABEL: define <vscale x 4 x float> @scalable_fp_dedup(
; SKIP-NOT: alloca <vscale x 4 x float>
; SKIP: fadd <vscale x 4 x float> %a, splat (float 1.500000e+00)
; SKIP: fmul <vscale x 4 x float> %b, splat (float 1.500000e+00)
  %b = fadd <vscale x 4 x float> %a, splat (float 1.500000e+00)
  %c = fmul <vscale x 4 x float> %b, splat (float 1.500000e+00)
  ret <vscale x 4 x float> %c
}

define ppc_fp128 @ppc_fp128_dedup(ppc_fp128 %x) {
; SKIP-LABEL: define ppc_fp128 @ppc_fp128_dedup(
; SKIP-NOT: alloca ppc_fp128
; SKIP: fadd ppc_fp128 %x, 1.500000e+00
; SKIP: fmul ppc_fp128 %y, 1.500000e+00
  %y = fadd ppc_fp128 %x, 0xM3FF80000000000000000000000000000
  %z = fmul ppc_fp128 %y, 0xM3FF80000000000000000000000000000
  ret ppc_fp128 %z
}
