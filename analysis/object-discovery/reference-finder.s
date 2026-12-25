FUNCTION 5a8c88
5a8c88: ret 
5a8c8c: cbz x0, #0x5a8cb0
5a8c90: cbnz x1, #0x5a8cb0
5a8c94: str x30, [sp, #-0x10]!
5a8c98: adrp x8, #0xa1e000
5a8c9c: ldr x8, [x8, #0xfa0]
5a8ca0: blr x8
5a8ca4: mov x0, xzr
5a8ca8: ldr x30, [sp], #0x10
5a8cac: ret 
5a8cb0: adrp x8, #0xa1e000
5a8cb4: mov x0, x1
5a8cb8: ldr x2, [x8, #0xf80]
5a8cbc: br x2
5a8cc0: stp x30, x23, [sp, #-0x30]!
5a8cc4: stp x22, x21, [sp, #0x10]
5a8cc8: stp x20, x19, [sp, #0x20]
5a8ccc: ldr x22, [x0]
5a8cd0: ldr x23, [x22]
5a8cd4: cbz x23, #0x5a8d68
5a8cd8: ldr x8, [x22, #8]
5a8cdc: mov x19, x0
5a8ce0: mov x0, x23
5a8ce4: cmp x8, x23
5a8ce8: b.eq #0x5a8d54
5a8cec: sub x20, x8, #0x18
5a8cf0: b #0x5a8d04
5a8cf4: sub x8, x20, #0x30
5a8cf8: sub x20, x20, #0x48
5a8cfc: cmp x8, x23
5a8d00: b.eq #0x5a8d4c
5a8d04: mov x21, x20
5a8d08: ldr x1, [x21], #0xffffffffffffffe8
5a8d0c: cbz x1, #0x5a8d20
5a8d10: mov x0, x20
5a8d14: bl #0x5a8d78
5a8d18: ldr x0, [x20]
5a8d1c: bl #0x9318fc
5a8d20: ldr x1, [x21]
5a8d24: cbz x1, #0x5a8d38
5a8d28: mov x0, x21
5a8d2c: bl #0x5a8f98
5a8d30: ldr x0, [x21]
5a8d34: bl #0x9318fc
5a8d38: ldurb w8, [x20, #-0x30]
5a8d3c: tbz w8, #0, #0x5a8cf4
5a8d40: ldur x0, [x20, #-0x20]
5a8d44: bl #0x9318fc
5a8d48: b #0x5a8cf4
5a8d4c: ldr x8, [x19]
5a8d50: ldr x0, [x8]
5a8d54: str x23, [x22, #8]
5a8d58: ldp x20, x19, [sp, #0x20]
5a8d5c: ldp x22, x21, [sp, #0x10]
5a8d60: ldp x30, x23, [sp], #0x30
5a8d64: b #0x9318fc
5a8d68: ldp x20, x19, [sp, #0x20]
5a8d6c: ldp x22, x21, [sp, #0x10]
5a8d70: ldp x30, x23, [sp], #0x30
5a8d74: ret 
5a8d78: str x30, [sp, #-0x30]!
5a8d7c: stp x22, x21, [sp, #0x10]
5a8d80: stp x20, x19, [sp, #0x20]
5a8d84: ldr x22, [x0, #8]
FUNCTION 5a8b5c
5a8b5c: stp x30, x27, [sp, #-0x50]!
5a8b60: stp x26, x25, [sp, #0x10]
5a8b64: stp x24, x23, [sp, #0x20]
5a8b68: stp x22, x21, [sp, #0x30]
5a8b6c: stp x20, x19, [sp, #0x40]
5a8b70: cmp w1, #1
5a8b74: b.lt #0x5a8c68
5a8b78: ldp x20, x8, [x2, #8]
5a8b7c: sxtw x26, w1
5a8b80: mov x19, x2
5a8b84: mov x21, x0
5a8b88: sub x9, x8, x20
5a8b8c: cmp x26, x9, asr #3
5a8b90: b.le #0x5a8be8
5a8b94: ldr x22, [x19]
5a8b98: sub x23, x20, x22
5a8b9c: asr x25, x23, #3
5a8ba0: add x9, x25, x26
5a8ba4: lsr x10, x9, #0x3d
5a8ba8: cbnz x10, #0x5a8c80
5a8bac: sub x8, x8, x22
5a8bb0: mov x11, #0x7ffffffffffffff8
5a8bb4: asr x10, x8, #2
5a8bb8: cmp x10, x9
5a8bbc: csel x9, x10, x9, hi
5a8bc0: cmp x8, x11
5a8bc4: mov x8, #0x1fffffffffffffff
5a8bc8: csel x27, x9, x8, lo
5a8bcc: cbz x27, #0x5a8c08
5a8bd0: lsr x8, x27, #0x3d
5a8bd4: cbnz x8, #0x5a8c84
5a8bd8: lsl x0, x27, #3
5a8bdc: bl #0x9c5b20
5a8be0: mov x24, x0
5a8be4: b #0x5a8c0c
5a8be8: lsl x22, x26, #3
5a8bec: mov x0, x20
5a8bf0: mov x1, x21
5a8bf4: mov x2, x22
5a8bf8: bl #0x9c6520
5a8bfc: add x8, x20, x22
5a8c00: str x8, [x19, #8]
5a8c04: b #0x5a8c68
5a8c08: mov x24, xzr
5a8c0c: add x25, x24, x25, lsl #3
5a8c10: lsl x26, x26, #3
5a8c14: mov x1, x21
5a8c18: add x27, x24, x27, lsl #3
5a8c1c: mov x0, x25
5a8c20: mov x2, x26
5a8c24: bl #0x9c6540
5a8c28: mov x0, x24
5a8c2c: mov x1, x22
5a8c30: mov x2, x23
5a8c34: add x21, x25, x26
5a8c38: str x20, [x19, #8]
5a8c3c: bl #0x9c6540
5a8c40: stp x24, x21, [x19]
5a8c44: str x27, [x19, #0x10]
5a8c48: cbz x22, #0x5a8c68
5a8c4c: mov x0, x22
5a8c50: ldp x20, x19, [sp, #0x40]
5a8c54: ldp x22, x21, [sp, #0x30]
5a8c58: ldp x24, x23, [sp, #0x20]
5a8c5c: ldp x26, x25, [sp, #0x10]
5a8c60: ldp x30, x27, [sp], #0x50
5a8c64: b #0x9318fc
5a8c68: ldp x20, x19, [sp, #0x40]
5a8c6c: ldp x22, x21, [sp, #0x30]
5a8c70: ldp x24, x23, [sp, #0x20]
5a8c74: ldp x26, x25, [sp, #0x10]
5a8c78: ldp x30, x27, [sp], #0x50
5a8c7c: ret 
5a8c80: bl #0x9c5e70
FUNCTION 5a26b0
5a26b0: str x30, [sp, #-0x20]!
5a26b4: stp x20, x19, [sp, #0x10]
5a26b8: mov x19, x8
5a26bc: adrp x8, #0xa1f000
5a26c0: ldr x8, [x8, #0x600]
5a26c4: stp xzr, xzr, [x19]
5a26c8: str xzr, [x19, #0x10]
5a26cc: cbz x8, #0x5a270c
5a26d0: nop 
5a26d4: adr x4, #0x5a8c88
5a26d8: nop 
5a26dc: adr x2, #0x5a8b5c
5a26e0: mov w1, wzr
5a26e4: mov x3, x19
5a26e8: mov x5, x4
5a26ec: blr x8
5a26f0: adrp x8, #0xa1f000
5a26f4: mov x19, x0
5a26f8: ldr x8, [x8, #0x5a0]
5a26fc: blr x8
5a2700: adrp x8, #0xa1f000
5a2704: add x8, x8, #0x620
5a2708: b #0x5a2778
5a270c: adrp x8, #0xa1f000
5a2710: mov x20, x0
5a2714: ldr x8, [x8, #0x540]
5a2718: blr x8
5a271c: adrp x8, #0xa1f000
5a2720: nop 
5a2724: adr x2, #0x5a8b5c
5a2728: ldr x8, [x8, #0x580]
5a272c: nop 
5a2730: adr x4, #0x5a8c8c
5a2734: mov x0, x20
5a2738: mov w1, wzr
5a273c: mov x3, x19
5a2740: blr x8
5a2744: adrp x8, #0xa1f000
5a2748: mov x19, x0
5a274c: ldr x8, [x8, #0x5a0]
5a2750: blr x8
5a2754: adrp x8, #0xa1f000
5a2758: mov x0, x19
5a275c: ldr x8, [x8, #0x5c0]
5a2760: blr x8
5a2764: adrp x8, #0xa1f000
5a2768: ldr x8, [x8, #0x560]
5a276c: blr x8
5a2770: adrp x8, #0xa1f000
5a2774: add x8, x8, #0x5e0
5a2778: mov x0, x19
5a277c: ldp x20, x19, [sp, #0x10]
5a2780: ldr x1, [x8]
5a2784: ldr x30, [sp], #0x20
5a2788: br x1
5a278c: sub sp, sp, #0x70
