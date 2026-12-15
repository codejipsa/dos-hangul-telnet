; Copyright 2026 코드집사 (codejipsa) <codejipsa@gmail.com>
; https://github.com/codejipsa/codejipsa-tcp
; SPDX-License-Identifier: Apache-2.0
;
; packet driver receiver upcall.
;   AX=0, CX=length -> return ES:DI = buffer, or 0:0 to drop
;   AX=1, DS:SI = filled buffer -> mark the slot ready
; Slots are handed out in order, so the C side reads them in arrival order.

.8086
.model small

NSLOT   equ 8
SLOTSZ  equ 1536

public rx_upcall, rx_state, rx_len, rx_buf

.data
rx_state db NSLOT dup(0)        ; 0 free, 1 filling, 2 ready
rx_len   dw NSLOT dup(0)
rx_put   dw 0
rx_fill  dw 0

.data?
rx_buf   db NSLOT*SLOTSZ dup(?)

.code
rx_upcall proc far
        push    ds
        push    bx
        push    ax
        mov     bx, DGROUP
        mov     ds, bx
        pop     ax
        or      ax, ax
        jnz     second

        cmp     cx, SLOTSZ
        ja      drop
        mov     bx, rx_put
        cmp     byte ptr rx_state[bx], 0
        jne     drop
        mov     rx_fill, bx
        mov     byte ptr rx_state[bx], 1
        shl     bx, 1
        mov     rx_len[bx], cx
        shr     bx, 1
        push    ax
        push    dx
        mov     ax, bx
        mov     dx, SLOTSZ
        mul     dx
        add     ax, offset rx_buf
        mov     di, ax
        pop     dx
        pop     ax
        inc     bx
        and     bx, NSLOT-1
        mov     rx_put, bx
        push    ds
        pop     es
        pop     bx
        pop     ds
        retf

drop:
        xor     di, di
        mov     es, di
        pop     bx
        pop     ds
        retf

second:
        mov     bx, rx_fill
        mov     byte ptr rx_state[bx], 2
        pop     bx
        pop     ds
        retf
rx_upcall endp

end
