/* KallistiOS ##version##
   Checks for immutable, host-packaged content in libPVR, the Chunk LZ4
   adapter, libOVL and KVX. Always validate on the host. For a diagnostic build,
   compile the target libraries with -DKOS_ASSET_CHECKS=1. */
#ifndef KOS_ASSET_CHECKS_H
#define KOS_ASSET_CHECKS_H

#ifndef KOS_ASSET_CHECKS
#ifdef __sh__
#define KOS_ASSET_CHECKS 0
#else
#define KOS_ASSET_CHECKS 1
#endif
#elif !defined(__sh__) && !KOS_ASSET_CHECKS
#error Host tools must validate packaged content
#endif

#endif
