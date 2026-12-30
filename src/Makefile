# Build the PS5 payload (ps5-payload-sdk)
#   export PS5_PAYLOAD_SDK=/opt/ps5-payload-sdk
#   make                             -> "ViceLuaTuner.elf"
#   make send PS5_HOST=IP-DE-TU-PS5   -> push to elfldr (port 9021)
PS5_HOST ?= ps5
PS5_PORT ?= 9021

ifeq ($(PS5_PAYLOAD_SDK),)
    ifneq ($(MAKECMDGOALS),clean)
        $(error PS5_PAYLOAD_SDK is undefined)
    endif
else
    include $(PS5_PAYLOAD_SDK)/toolchain/prospero.mk
endif

TOOL_VERSION := $(shell sed -n 's/^\#define TOOL_VERSION "\(.*\)"/\1/p' gtavi-unlockfps.c)
ELF := ViceLuaTuner.elf

CFLAGS := -Wall -Wextra -Werror -Os -I. -Icore -Ifg -Ilfc -Ivt
CORE_SRCS := gtavi-unlockfps.c core/build_profile.c core/ps5_sys.c core/ptwalk.c core/xom_inject.c core/force120_host.c core/heap_patch.c fg/fg_host.c lfc/lfc_host.c
VT_SRCS := vt/vt_bridge.c vt/vt_config.c vt/vt_web.c vt/vt_timecycle.c vt/vt_camera.c vt/vt_antidowngrade.c vt/vt_mediatile.c
VT_LIBS := -lSceIpmi -lSceAppInstUtil -lSceUserService -lSceSystemService -lSceVideoOut -lSceRegMgr
FG_CFLAGS := -Oz -fPIE -ffreestanding -fno-stack-protector -fomit-frame-pointer \
             -fno-asynchronous-unwind-tables -fno-unwind-tables -fno-plt -fno-jump-tables \
             -fmerge-all-constants -falign-functions=1 -fvisibility=hidden -mno-sse -Wall -Wextra -Werror -I. -Ifg
GPU_AS := $(shell command -v clang-18 || command -v clang)
GPU_OBJCOPY := $(shell command -v llvm-objcopy-18 || command -v llvm-objcopy || echo $(OBJCOPY))
GPU_OBJDUMP := $(shell command -v llvm-objdump-18 || command -v llvm-objdump)

all: gtavi

# Sources are finished elsewhere and copied in, often with their old date, so make must not go by dates. Each blob made of
# them has a .sum file: the checksums of the sources it was made from, written when that is done. When one of them is
# another one now, or came, or went, $(call changed,FILE.sum,SOURCES) names a target that never exists, and the blob is
# built again.
sums = $(shell cksum $(1) Makefile | tr '\n' ';')
changed = $(if $(filter-out x$(subst $(eval ) ,_,$(call sums,$(2))),x$(subst $(eval ) ,_,$(shell cat $(1) 2>/dev/null))),sources_changed)
.PHONY: sources_changed
sources_changed:

.INTERMEDIATE: fg_runtime_compact.bin fg_runtime_full.bin fg_runtime_only60.bin fg_runtime_tint.bin
# Three builds of the injected runtime: the compact one always fits, the full one adds elastic frame generation, and the
# one for a 60 Hz output leaves out what only a 120 Hz output needs and can run the shaders of fg_shkit.h. The fourth is that one with
# the picture's own pass (fg/fg_tint.h): a build of its own, so that the proven one stays byte for byte what it was.
FG_RT_BINS := fg_runtime_compact.bin fg_runtime_full.bin fg_runtime_only60.bin fg_runtime_tint.bin
# FG_LEAF and FG_JIT_LEAF functions promise to keep the registers of their callers, and clang 18 breaks that without a word when
# one of them makes a real call ("pop %rcx" then only evens out the stack; see fg/fg_sched.h). So look at the finished code.
# The other half of the promise is in the source: no argument narrower than 64 bits. The one below is older and only in the two
# builds that are not for 60 Hz; its code was looked at by hand.
FG_LEAF_CHECK = @test -n "$(GPU_OBJDUMP)" || { echo "fg_runtime.c: llvm-objdump is needed to check its leaf functions"; exit 1; }; \
	if sed -n '/^static .*FG_[A-Z]*_*LEAF[0-9]* /p' fg/fg_runtime.c fg/fg_sched.h | grep -v 'is_60hz_mode(const struct fg_rt_ctx [*]c, uint32_t base_us)' | \
	  grep -E '[(,] *(const +)?(u?int(8|16|32)_t|int|unsigned|char|short|float) +[a-z_0-9]+ *[,)]'; then echo "a leaf function takes arguments of 64 bits only (FG_JIT_ARG)"; exit 1; fi; \
	$(GPU_OBJDUMP) -d --no-show-raw-insn $(@:.bin=.elf) | awk -v names=" $$(sed -n 's/^static .*FG_[A-Z]*_*LEAF[0-9]* .*[ *]\([a-z_0-9]*\)(.*/\1/p' fg/fg_runtime.c fg/fg_sched.h | tr '\n' ' ')" ' \
	  /^[0-9a-f]+ <.*>:/ { f = $$2; gsub(/[<>:]/, "", f); leaf = index(names, " " f " "); n += leaf != 0; split("", had) } \
	  leaf && $$2 ~ /^call/ { print "fg_runtime.c: " f " must not call anything"; bad = 1 } \
	  leaf && $$2 ~ /^push/ { had[$$3] = 1 } \
	  leaf && $$2 ~ /^pop/ && !($$3 in had) { print "fg_runtime.c: " f " changes " $$3 " of its caller"; bad = 1 } \
	  END { if (n < 5) { print "fg_runtime.c: only " n + 0 " leaf functions found to check"; exit 1 } exit bad }'
FG_RT_DEPS := fg/fg_runtime.c fg/fg_runtime.h fg/fg_sched.h fg/fg_copy.h fg/fg_shkit.h fg/fg_lane.h fg/fg_tint.h fg/fg_runtime.ld offsets.h
fg_runtime_compact.bin: FG_RT_DEF := -DFG_ELASTIC=0
fg_runtime_compact.bin: FG_RT_MAX := 12144
fg_runtime_full.bin: FG_RT_DEF := -DFG_ELASTIC=1 -mllvm -enable-load-pre=false -mllvm -split-spill-mode=size
fg_runtime_full.bin: FG_RT_MAX := 13680
FG_RT_60 := -DFG_ELASTIC=1 -DFG_ONLY60=1 -mllvm -enable-load-pre=false -mllvm -split-spill-mode=size \
             -mllvm -two-entry-phi-node-folding-threshold=0 -mllvm -phi-node-folding-threshold=0 -mllvm -enable-gvn-memdep=false
fg_runtime_only60.bin: FG_RT_DEF := $(FG_RT_60)
fg_runtime_tint.bin: FG_RT_DEF := $(FG_RT_60) -DFG_TINT=1
# 128 more than the full one: there is no Force120 stub behind it (g_xom_builds in fg/fg_host.c)
fg_runtime_only60.bin fg_runtime_tint.bin: FG_RT_MAX := 13808
$(FG_RT_BINS): $(FG_RT_DEPS) $(call changed,fg_runtime.sum,$(FG_RT_DEPS))
	$(CC) $(FG_CFLAGS) $(FG_RT_DEF) -c fg/fg_runtime.c -o $(@:.bin=.o)
	$(LD) -T fg/fg_runtime.ld --build-id=none -o $(@:.bin=.elf) $(@:.bin=.o)
	$(if $(filter fg_runtime_only60.bin fg_runtime_tint.bin,$@),$(FG_LEAF_CHECK))
	$(OBJCOPY) -O binary -j .text $(@:.bin=.elf) $@
	@sz=$$(wc -c < $@ | tr -d ' '); echo "$@: $$sz / $(FG_RT_MAX) B"; test $$sz -le $(FG_RT_MAX) || { rm -f $@; exit 1; }
	rm -f $(@:.bin=.o) $(@:.bin=.elf)

fg_runtime_blob.h: $(FG_RT_BINS)
	{ echo '/* Auto-generated from fg/fg_runtime.c */'; \
	  echo 'static const uint8_t FG_RUNTIME_BLOB[] = {'; \
	  od -An -tx1 -v fg_runtime_compact.bin | awk '{ for (i=1; i<=NF; i++) printf "0x%s,", $$i; printf "\n"; }'; \
	  echo '};'; \
	  echo 'static const uint8_t FG_RUNTIME_FULL_BLOB[] = {'; \
	  od -An -tx1 -v fg_runtime_full.bin | awk '{ for (i=1; i<=NF; i++) printf "0x%s,", $$i; printf "\n"; }'; \
	  echo '};'; \
	  echo 'static const uint8_t FG_RUNTIME_ONLY60_BLOB[] = {'; \
	  od -An -tx1 -v fg_runtime_only60.bin | awk '{ for (i=1; i<=NF; i++) printf "0x%s,", $$i; printf "\n"; }'; \
	  echo '};'; \
	  echo 'static const uint8_t FG_RUNTIME_TINT_BLOB[] = {'; \
	  od -An -tx1 -v fg_runtime_tint.bin | awk '{ for (i=1; i<=NF; i++) printf "0x%s,", $$i; printf "\n"; }'; \
	  echo '};'; } > $@
	@printf '%s' '$(call sums,$(FG_RT_DEPS))' > fg_runtime.sum

LFC_RT_DEPS := lfc/lfc_runtime.c lfc/lfc_runtime.h lfc/lfc_sched.h fg/fg_runtime.ld fg/fg_runtime.h offsets.h
lfc_runtime_blob.h: $(LFC_RT_DEPS) $(call changed,lfc_runtime.sum,$(LFC_RT_DEPS))
	$(CC) $(FG_CFLAGS) -c lfc/lfc_runtime.c -o lfc_runtime.o
	$(LD) -T fg/fg_runtime.ld --build-id=none -o lfc_runtime.elf lfc_runtime.o
	$(OBJCOPY) -O binary -j .text lfc_runtime.elf lfc_runtime.bin
	@sz=$$(wc -c < lfc_runtime.bin); echo "LFC_RUNTIME_BLOB size: $$sz B"
	{ echo '/* Auto-generated from lfc/lfc_runtime.c */'; \
	  echo 'static const uint8_t LFC_RUNTIME_BLOB[] = {'; \
	  od -An -tx1 -v lfc_runtime.bin | awk '{ for (i=1; i<=NF; i++) printf "0x%s,", $$i; printf "\n"; }'; \
	  echo '};'; } > $@
	rm -f lfc_runtime.o lfc_runtime.elf lfc_runtime.bin
	@printf '%s' '$(call sums,$(LFC_RT_DEPS))' > lfc_runtime.sum

# The shaders of fg_shkit.h: fg/fg_inter.s, fg/fg_inter_pre.s and fg/fg_fill.s. A file that is not there makes an empty
# entry, and the runtime uses fg_blend.s. The line "VGPRS: <n>" of each file says how many VGPRs it uses. A line
# "PREPASS: 1" in fg_fill.s: fg_inter_pre.s runs before a fill too. The first shader goes by the same .sum file.
# "RELEASED: 1" in all three files: they are finished, and ViceTuner may switch them on by itself (fg_image=, fg_climb.h).
# As long as one of them does not have the line, the steps end at 4 and the page says nothing about a new image.
# fg/fg_grab.s is the capture on demand (vt/fg_grab.h): it needs none of these lines but VGPRS.
FG_SHX_SRC := $(wildcard fg/fg_inter.s fg/fg_inter_pre.s fg/fg_fill.s fg/fg_grab.s)
FG_SHX := $(patsubst fg/%.s,%.shx,$(FG_SHX_SRC))
FG_SHX_DEPS := fg/fg_blend.s $(FG_SHX_SRC) Makefile
FG_SHX_NEW := $(call changed,fg_shaderx.sum,$(FG_SHX_DEPS))

fg_shader_blob.h: fg/fg_blend.s $(FG_SHX_NEW)
	$(GPU_AS) -x assembler --target=amdgcn-amd-amdhsa -mcpu=gfx1013 -mwavefrontsize64 -c fg/fg_blend.s -o fg_blend.o
	$(GPU_OBJCOPY) -O binary -j .text fg_blend.o fg_blend.bin
	{ echo '/* Auto-generated from fg/fg_blend.s (PS5 Oberon gfx1013) */'; \
	  echo 'static const uint8_t FG_SHADER_BLOB[] = {'; \
	  od -An -tx1 -v fg_blend.bin | awk '{ for (i=1; i<=NF; i++) printf "0x%s,", $$i; printf "\n"; }'; \
	  echo '};'; } > $@
	rm -f fg_blend.o fg_blend.bin

# A kernel that uses more registers than it declares writes into those of other waves and can hang the GPU, and nothing
# later on would notice: the highest one that the disassembler shows must be below the declared number.
%.shx: fg/%.s $(FG_SHX_NEW)
	$(GPU_AS) -x assembler --target=amdgcn-amd-amdhsa -mcpu=gfx1013 -mwavefrontsize64 -c $< -o $*.sho
	@said=$$(sed -n 's/.*VGPRS: *\([0-9][0-9]*\).*/\1/p' $< | head -1); test -n "$$said" || { echo "$<: no VGPRS: line"; exit 1; }; \
	test -n "$(GPU_OBJDUMP)" || { echo "$<: llvm-objdump is needed to check its VGPRs"; exit 1; }; \
	$(GPU_OBJDUMP) -d --no-show-raw-insn $*.sho | sed 's,//.*,,' | grep -Eo '[^a-z0-9_]v(\[[0-9]+:[0-9]+\]|[0-9]+)' | grep -Eo '[0-9]+\]?$$' | tr -d ']' | \
	  awk -v said="$$said" -v f="$<" '$$1 + 1 > top { top = $$1 + 1 } END { \
	    if (!top) { print f ": no VGPRs found in the disassembly"; exit 1 } \
	    if (top > said + 0) { print f ": says VGPRS: " said " but uses v" top - 1 ", so it needs " top; exit 1 } \
	    print f ": " said " VGPRs declared, " top " used" }'
	$(GPU_OBJCOPY) -O binary -j .text $*.sho $@
	@echo "$@: $$(wc -c < $@ | tr -d ' ') B"

fg_shaderx_blob.h: $(FG_SHX) $(FG_SHX_NEW)
	{ echo '/* Auto-generated from fg/fg_inter.s, fg/fg_inter_pre.s, fg/fg_fill.s (PS5 Oberon gfx1013) */'; \
	  for n in fg_inter fg_inter_pre fg_fill fg_grab; do \
	    N=$$(echo $$n | tr a-z A-Z); \
	    if test -f fg/$$n.s; then \
	      echo "#define $${N}_VGPRS $$(sed -n 's/.*VGPRS: *\([0-9][0-9]*\).*/\1/p' fg/$$n.s | head -1)u"; \
	      echo "#define $${N}_RELEASED $$(grep -Eq 'RELEASED: 1([^0-9]|$$)' fg/$$n.s && echo 1u || echo 0u)"; \
	      echo "#define $${N}_LEN (uint32_t)sizeof($${N}_CODE)"; \
	      echo "static const uint8_t $${N}_CODE[] = {"; \
	      od -An -tx1 -v $$n.shx | awk '{ for (i=1; i<=NF; i++) printf "0x%s,", $$i; printf "\n"; }'; \
	    else \
	      echo "#define $${N}_VGPRS 0u"; echo "#define $${N}_RELEASED 0u"; echo "#define $${N}_LEN 0u"; echo "static const uint8_t $${N}_CODE[] = { 0u"; \
	    fi; echo '};'; \
	  done; \
	  echo "#define FG_FILL_PREPASS $$(grep -q 'PREPASS: 1' fg/fg_fill.s 2>/dev/null && echo 1u || echo 0u)"; } > $@
	@printf '%s' '$(call sums,$(FG_SHX_DEPS))' > fg_shaderx.sum

# The bands and the colours (fg/fg_tint.h): a header of its own, so that nothing of the generated image is another one because of it.
FG_TINT_DEPS := fg/fg_tint.s Makefile
FG_TINT_NEW := $(call changed,fg_tint.sum,$(FG_TINT_DEPS))
fg_tint.shx: $(FG_TINT_NEW)
fg_tint_blob.h: fg_tint.shx $(FG_TINT_NEW)
	{ echo '/* Auto-generated from fg/fg_tint.s (PS5 Oberon gfx1013) */'; \
	  echo "#define FG_TINT_BEFORE 0x$$($(GPU_OBJDUMP) -t fg_tint.sho | awk '$$NF == "fg_tint_before" { print substr($$1, 9) }')u"; \
	  echo 'static const uint8_t FG_TINT_CODE[] = {'; \
	  od -An -tx1 -v fg_tint.shx | awk '{ for (i=1; i<=NF; i++) printf "0x%s,", $$i; printf "\n"; }'; \
	  echo '};'; } > $@
	@printf '%s' '$(call sums,$(FG_TINT_DEPS))' > fg_tint.sum

vt_ui_blob.h: ../ui/index.html $(call changed,vt_ui.sum,../ui/index.html)
	{ echo '/* Auto-generated from ui/index.html */'; \
	  echo 'static const uint8_t VT_UI_HTML[] = {'; \
	  od -An -tx1 -v ../ui/index.html | awk '{ for (i=1; i<=NF; i++) printf "0x%s,", $$i; printf "\n"; }'; \
	  echo '};'; } > $@
	@printf '%s' '$(call sums,../ui/index.html)' > vt_ui.sum

vt_icon_data.h: ../assets/icon0.png
	{ echo '/* Auto-generated from assets/icon0.png */'; \
	  echo 'static const uint8_t VT_ICON_PNG[] = {'; \
	  od -An -tx1 -v ../assets/icon0.png | awk '{ for (i=1; i<=NF; i++) printf "0x%s,", $$i; printf "\n"; }'; \
	  echo '};'; } > $@

gtavi: fg_runtime_blob.h lfc_runtime_blob.h fg_shader_blob.h fg_shaderx_blob.h fg_tint_blob.h vt_ui_blob.h vt_icon_data.h
	$(CC) $(CFLAGS) -o "$(ELF)" $(CORE_SRCS) $(VT_SRCS) $(VT_LIBS)

send: gtavi
	$(PS5_DEPLOY) -h $(PS5_HOST) -p $(PS5_PORT) "$(ELF)"

clean:
	rm -f "$(ELF)" gtavi-unlockfps.elf fg_runtime_compact.* fg_runtime_full.* fg_runtime_only60.* fg_runtime_tint.* fg_tint.shx fg_tint.sho fg_tint.sum fg_tint_blob.h fg_runtime_blob.h fg_blend.o fg_blend.bin fg_shader_blob.h *.shx *.sho fg_shaderx.sum fg_runtime.sum lfc_runtime.sum vt_ui.sum fg_shaderx_blob.h vt_ui_blob.h vt_icon_data.h lfc_runtime.o lfc_runtime.elf lfc_runtime.bin lfc_runtime_blob.h

.PHONY: all gtavi send clean
