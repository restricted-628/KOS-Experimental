# KallistiOS ##version##
# Optional explicit build; no default addon hook.
TARGET = libOVL.a
OBJS = overlay.o package.o sha256.o
include $(KOS_BASE)/addons/Makefile.prefab

overlay.o package.o: package.h
overlay.o sha256.o: sha256.h
