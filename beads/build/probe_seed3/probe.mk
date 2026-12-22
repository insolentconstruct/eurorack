# Seed3 timing probe: one Plaits or Rings voice beside the granular engine.
# Run in the build image, from the repository root:
#   make -f beads/build/probe_seed3/probe.mk OUT=/tmp/o
OUT ?= /tmp/o
all:
	bash beads/build/probe_seed3/build.sh $(OUT)
