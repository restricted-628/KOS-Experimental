/* KallistiOS ##version##
   Validate immutable content in the host tools only. Never gate runtime
   transfer, capacity, decoder or ownership checks on this setting. */
#ifndef KOS_ASSET_CHECKS_H
#define KOS_ASSET_CHECKS_H

#ifdef __sh__
#if defined(KOS_ASSET_CHECKS) && KOS_ASSET_CHECKS
#error Validate assets on the host before deployment
#endif
#ifndef KOS_ASSET_CHECKS
#define KOS_ASSET_CHECKS 0
#endif
#elif defined(KOS_ASSET_CHECKS) && !KOS_ASSET_CHECKS
#error Host tools must validate packaged content
#elif !defined(KOS_ASSET_CHECKS)
#define KOS_ASSET_CHECKS 1
#endif

#endif
