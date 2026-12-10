# Build dependencies, included at the end of boot/Makefile and of the sub-makes (p96, macfs, net, cd32).
# Every compile rule
#   - sets its own flags after $(CFLAGS) in CF (a target- or pattern-specific variable: "<target>: CF = -Os").
#     A target without its own CF takes the CF of the target that first asks for it (GNU make passes
#     target-specific values on to prerequisites), so only compile targets set CF, and a compile target that
#     is a prerequisite of another one sets it even when empty (p96 offs.h, net rt.o);
#   - compiles with $(CCMD) $(DEP), so it writes <target>.d (gcc -MMD -MP: the headers it read, its target
#     the rule's target), which the Makefile includes (-include $(wildcard <dir>/*.d));
#   - depends on <target>.cmd: the compiler's version and $(CCMD), rewritten only when they change.
# A changed header, CFLAGS, flag variable (DEVFLAGS, S2FLAGS, ...) or compiler rebuilds exactly the targets
# that use it. The .cmd rule runs on every make (FORCE); make takes a file whose time did not change as up to
# date (GNU make 3.81, /usr/bin/make); make -n lists every compile, as it cannot know a record unchanged. A
# generated header (out/kssites.h) stays a named prerequisite: the first build has no .d file yet.
CCVER := $(shell $(CC) -dumpfullversion 2>/dev/null)
CCMD   = $(CC) $(CFLAGS) $(CF)
DEP    = -MMD -MP -MT $@ -MF $@.d
CMDREC = $(CCVER) $(CCMD)

# A changed record is written once the clock has passed the second of its target's time: make 3.81 compares
# times in whole seconds, so a record of the target's second would not count as newer.
%.cmd: FORCE
	@mkdir -p $(@D); c='$(subst ','\'',$(CMDREC))'; [ "$$(cat $@ 2>/dev/null)" = "$$c" ] || { \
	  t=$$(stat -f %m $(@:.cmd=) 2>/dev/null || echo 0); while [ $$(date +%s) -le $$t ]; do sleep 0.1; done; \
	  printf '%s\n' "$$c" > $@; }
FORCE:
# kept: make deletes files that only a pattern rule names once the build is done
.PRECIOUS: %.cmd
# no suffix rules: an object's record is made through %.cmd, so make would take a built-in rule whose source is
# a named target first (%.o from %.mod: out/bootmenu.o from out/bootmenu.mod with Modula-2's m2c)
.SUFFIXES:
