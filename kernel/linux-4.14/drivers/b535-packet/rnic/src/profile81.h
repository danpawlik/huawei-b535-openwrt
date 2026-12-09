#ifndef B535_PROFILE81_H
#define B535_PROFILE81_H
/* Genuine numeric registrations from native image. Header enum untouched. */
#define ACPU_FID_ADS_UL 5u
#define ACPU_FID_ADS_DL 6u
#include <linux/printk.h>
#include <linux/ratelimit.h>
static inline void b535_log81(unsigned m,const char*s,unsigned a,unsigned b,unsigned c,unsigned d)
{pr_warn_ratelimited("b535-rnic-ads81 m=%u %.120s [%08x %08x %08x %08x]\n",m,s?s:"<null>",a,b,c,d);}
#undef TAF_LOG
#define TAF_LOG(Mod,Sub,Level,String) b535_log81((Mod),(String),0,0,0,0)
#undef TAF_LOG1
#define TAF_LOG1(Mod,Sub,Level,String,P1) b535_log81((Mod),(String),(unsigned)(P1),0,0,0)
#undef TAF_LOG2
#define TAF_LOG2(Mod,Sub,Level,String,P1,P2) b535_log81((Mod),(String),(unsigned)(P1),(unsigned)(P2),0,0)
#undef TAF_LOG3
#define TAF_LOG3(Mod,Sub,Level,String,P1,P2,P3) b535_log81((Mod),(String),(unsigned)(P1),(unsigned)(P2),(unsigned)(P3),0)
#undef TAF_LOG4
#define TAF_LOG4(Mod,Sub,Level,String,P1,P2,P3,P4) b535_log81((Mod),(String),(unsigned)(P1),(unsigned)(P2),(unsigned)(P3),(unsigned)(P4))
#endif
