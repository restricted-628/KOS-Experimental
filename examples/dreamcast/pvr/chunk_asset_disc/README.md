# Direct-disc Chunk model asset benchmark

This example compares the two native input paths for a compressed Chunk
model asset:
direct GD-DMA into system RAM, and direct GD-DMA into a caller-owned GAPS
SRAM lease followed by timed G2-DMA into system RAM. It performs no BIOS
filesystem payload reads and does not allocate a worker or fiber. Each path
then decodes independent LZ4 blocks into final memory. The loader performs
section CRC verification and complete model admission.
Decode time is reported separately from transport time.
The generated fixture uses stable texture identifier 7 only to preserve the
shared model's authored UV stream; this benchmark does not allocate or upload
a texture because it performs no rendering.

The build creates `chunk-asset-model.chk`; place that file at the root of the
test ISO as `/chunk-asset-model.chk`. The normal ISO9660 path is used only to
discover its FAD and exact recorded size. Defining both `CHUNK_ASSET_FAD` and
`CHUNK_ASSET_BYTES` bypasses even that metadata lookup. The GAPS comparison is
skipped when the bridge is absent, another owner holds it, or a resident
IP/unclassified dcload loader protects it; the direct-RAM pipeline must still
pass. The comparison acquires exclusive STAGING ownership and releases its
lease and owner only after DMA retires. Use disc or known serial-loader boot
for staging; stopping KOS networking alone does not detach an IP loader.
