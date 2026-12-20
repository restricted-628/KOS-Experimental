/*	$NetBSD: cpu_in_cksum.S,v 1.12 2024/02/07 04:20:27 msaitoh Exp $	*/

/*-
 * Copyright (c) 2000 SHIMIZU Ryo
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 * 3. The name of the author may not be used to endorse or promote products
 *    derived from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE AUTHOR ``AS IS'' AND ANY EXPRESS OR
 * IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES
 * OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED.
 * IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY DIRECT, INDIRECT,
 * INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT
 * NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */


/* KOS contiguous-packet adaptation for little-endian SH-4.
   r4 data, r5 byte count, r6 initial unfolded 16-bit sum. */
    .text
    .align 2
    .global _net_ipv4_checksum
    .type _net_ipv4_checksum, @function

#define reg_byte_swapped r1
#define reg_mlen r5
#define reg_tmp3 r3
#define reg_w r4
#define reg_sum r7

#define	REDUCE	\
	swap.w	reg_sum, r0		; \
	extu.w	reg_sum, reg_sum	; \
	extu.w	r0, r0			; \
	add	r0, reg_sum

#define	ROL	\
	shll8	reg_sum

#define	ADDB	\
	mov.b	@reg_w+, r0	; \
	extu.b	r0, r0		; \
	add	r0, reg_sum	; \
	ROL			; \
	not	reg_byte_swapped, reg_byte_swapped
#define	ADDS	\
	mov.w	@reg_w+, r0	; \
	extu.w	r0, r0		; \
	add	r0, reg_sum

#define	ADDCL	\
	mov.l	@reg_w+, r0	; \
	addc	r0, reg_sum

#define	FORWARD1	\
	add	#-1, reg_mlen

#define	FORWARD2	\
	add	#-2, reg_mlen



_net_ipv4_checksum:
    sts.l pr, @-r15
    extu.w r6, reg_sum
    tst reg_mlen, reg_mlen
    bt/s .L_finish
     mov #0, reg_byte_swapped
	mov	reg_w, r0
	tst	#1, r0
	bt/s	1f
	REDUCE		/* 1st instruction break only r0 */
	ADDB
	FORWARD1
1:


	mov	#1, r0
	cmp/hi	r0, reg_mlen
	bf/s	1f
	mov	reg_w, r0
	tst	#2, r0
	bt/s	1f
	REDUCE		/* 1st instruction break only r0 */
	ADDS
	FORWARD2
1:



	mov	#127, r0
	cmp/hi	r0, reg_mlen
	bf	1f

do_cksum128:
	bsr	cksum128
	 nop

	mov	#127, r0
	cmp/hi	r0, reg_mlen
	bt	do_cksum128
1:


	bsr	cksum128mod
	 nop

	REDUCE

	mov	#1, r0
	cmp/hi	r0, reg_mlen
	bf	1f
	ADDS
	FORWARD2
1:

	mov	reg_mlen, r0
	tst	#1, r0
	bt	1f
	ADDB
1:


.L_finish:
	tst	reg_byte_swapped, reg_byte_swapped
	bt/s	1f
	REDUCE		/* 1st instruction break only r0 */
	ROL
1:

	REDUCE
	REDUCE

    not reg_sum, r0
    lds.l @r15+, pr
    rts
     extu.w r0, r0

	.align	2
cksum128mod:
	mov	reg_mlen, r0
	and	#124, r0
	sub	r0, reg_mlen
	mov	r0, reg_tmp3

	mova	cksum128_tail, r0
	sub	reg_tmp3, r0
	jmp	@r0
	 clrt

	.align	2
cksum128:
	add	#-128, reg_mlen
	clrt

cksum128_unroll:
	ADDCL
	ADDCL
	ADDCL
	ADDCL
	ADDCL
	ADDCL
	ADDCL
	ADDCL
	ADDCL
	ADDCL
	ADDCL
	ADDCL
	ADDCL
	ADDCL
	ADDCL
	ADDCL
	ADDCL
	ADDCL
	ADDCL
	ADDCL
	ADDCL
	ADDCL
	ADDCL
	ADDCL
	ADDCL
	ADDCL
	ADDCL
	ADDCL
	ADDCL
	ADDCL
	ADDCL
	ADDCL
cksum128_tail:
	mov	#0, r0
	rts
	 addc	r0, reg_sum
    .size _net_ipv4_checksum, .-_net_ipv4_checksum
