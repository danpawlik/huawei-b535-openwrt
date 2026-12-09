# Self-contained Kbuild. Vendor headers live under $(src)/vendor/incNN.
# IRQF_NO_AUTOEN must exist in include/linux/interrupt.h (see patches/irqf-no-autoen.patch).
ccflags-y += -I$(src) -I$(src)/compat
ccflags-y += $(addprefix -I,$(wildcard $(srctree)/$(src)/vendor/inc*))
ccflags-y += $(addprefix -I,$(wildcard $(srctree)/$(src)/vendor/inc*/acore $(srctree)/$(src)/vendor/inc*/common $(srctree)/$(src)/vendor/inc*/soc $(srctree)/$(src)/vendor/inc*/common/soc $(srctree)/$(src)/vendor/inc*/acore/drv))
ccflags-y += $(addprefix -I,$(wildcard $(src)/vendor/inc*))
ccflags-y += $(addprefix -I,$(wildcard $(src)/vendor/inc*/acore))
ccflags-y += $(addprefix -I,$(wildcard $(src)/vendor/inc*/common))
ccflags-y += $(addprefix -I,$(wildcard $(src)/vendor/inc*/soc))
ccflags-y += $(addprefix -I,$(wildcard $(src)/vendor/inc*/common/soc))
ccflags-y += $(addprefix -I,$(wildcard $(src)/vendor/inc*/acore/drv))
obj-$(CONFIG_B535_ICC58) += b535-icc58.o
b535-icc58-y := b535_shared_ddr.o b535_slice.o b535_console_log.o disabled_reset.o integration.o ipc_balong.o icc_core.o icc_linux.o icc_debug.o adp_icc.o icc_ring_gate.o
b535-icc58-y += mlog_logic.o mlog_mod.o

b535-icc58-y += early_queue_trace.o
