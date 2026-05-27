# Battlezone – Sega Genesis Port
# Requires SGDK 1.70
#
# Usage:
#   Set GDK to your SGDK root, then:
#     make -f $(GDK)/makefile.gen       (direct, as shown in error log)
#   OR:
#     make                              (uses this wrapper)
#
# The SGDK makefile.gen auto-discovers all src/*.c files.

GDK ?= /opt/sgdk

include $(GDK)/makefile.gen
