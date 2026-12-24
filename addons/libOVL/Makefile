# KallistiOS ##version##
# Optional explicit build; no default addon hook.
TARGET = libOVL.a
OBJS = bank.o overlay.o package.o sha256.o
include $(KOS_BASE)/addons/Makefile.prefab

overlay.o package.o: package.h
overlay.o sha256.o bank.o: sha256.h
bank.o: ../include/kos/ovl_bank.h
overlay.o package.o bank.o: ../include/kos/asset_checks.h
