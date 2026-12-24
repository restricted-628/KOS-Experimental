# KallistiOS ##version##
# Optional explicit build; no default addon hook.
TARGET = libOVL.a
OBJS = bank.o overlay.o package.o
include $(KOS_BASE)/addons/Makefile.prefab

overlay.o package.o: package.h
bank.o: ../include/kos/ovl_bank.h
overlay.o package.o bank.o: ../include/kos/asset_checks.h
