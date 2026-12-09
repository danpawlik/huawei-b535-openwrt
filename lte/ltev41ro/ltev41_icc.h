#ifndef LTEV41_ICC_H
#define LTEV41_ICC_H

#include <linux/types.h>

struct mem_ctrl124 {
	void *sv;
	void *sp;
	u32 ss;
	void *dv;
	void *dp;
	u32 ds;
};

struct ltev41_icc_ops {
	int (*providers_ready)(void);
	int (*event_register)(u32, int (*)(u32, u32, void *), void *, void *, void *);
	int (*send)(u32, u32, u8 *, u32);
	int (*read)(u32, u8 *, u32);
	struct mem_ctrl124 *mem;
};

extern const struct ltev41_icc_ops *icc_ops;

#endif
