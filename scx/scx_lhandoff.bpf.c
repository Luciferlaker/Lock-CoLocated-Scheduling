/* SPDX-License-Identifier: GPL-2.0 */
/*
 * scx_lhandoff - sched_ext 调度器
 * 仅基于 allowlist 控制任务，避免依赖用户态 hints。
 */
#include "vmlinux.h"
#include <bpf/bpf_helpers.h>
#include <bpf/bpf_tracing.h>
#include <bpf/bpf_core_read.h>

char _license[] SEC("license") = "GPL";

/* ========== 配置常量 ========== */
#define LH_MAX_ALLOWED_TGIDS    256

#define LH_SLICE_NORMAL_NS      (5 * 1000 * 1000)

/* ========== BPF Maps ========== */
struct {
    __uint(type, BPF_MAP_TYPE_HASH);
    __uint(max_entries, LH_MAX_ALLOWED_TGIDS);
    __type(key, u32);
    __type(value, u8);
} allowed_tgids SEC(".maps");

/* task_storage: 缓存 controlled 状态 */
struct task_ctx {
    bool controlled;
    bool checked;
};

struct {
    __uint(type, BPF_MAP_TYPE_TASK_STORAGE);
    __uint(map_flags, BPF_F_NO_PREALLOC);
    __type(key, int);
    __type(value, struct task_ctx);
} task_ctx_map SEC(".maps");

/* ========== 辅助函数 ========== */
static __always_inline bool is_task_controlled(struct task_struct *p)
{
    struct task_ctx *ctx;
    u32 tgid;
    u8 *allowed;

    ctx = bpf_task_storage_get(&task_ctx_map, p, NULL, 0);
    if (ctx && ctx->checked)
        return ctx->controlled;

    tgid = BPF_CORE_READ(p, tgid);
    allowed = bpf_map_lookup_elem(&allowed_tgids, &tgid);

    ctx = bpf_task_storage_get(&task_ctx_map, p, NULL,
                               BPF_LOCAL_STORAGE_GET_F_CREATE);
    if (ctx) {
        ctx->controlled = (allowed != NULL);
        ctx->checked = true;
    }

    return allowed != NULL;
}

/* ========== sched_ext ops ========== */
SEC("struct_ops/lhandoff_select_cpu")
s32 BPF_PROG(lhandoff_select_cpu, struct task_struct *p, s32 prev_cpu, u64 wake_flags)
{
    if (!is_task_controlled(p))
        return prev_cpu;

    return prev_cpu;
}

SEC("struct_ops/lhandoff_enqueue")
void BPF_PROG(lhandoff_enqueue, struct task_struct *p, u64 enq_flags)
{
    u64 slice = LH_SLICE_NORMAL_NS;

    if (!is_task_controlled(p)) {
        /* 非受控任务：使用 global DSQ */
        scx_bpf_dsq_insert(p, SCX_DSQ_GLOBAL, LH_SLICE_NORMAL_NS, 0);
        return;
    }

    scx_bpf_dsq_insert(p, SCX_DSQ_GLOBAL, slice, 0);
}

/* 不实现 dispatch - 让内核使用默认行为 */

SEC("struct_ops.s/lhandoff_init")
s32 BPF_PROG(lhandoff_init)
{
    /* 使用内置的 SCX_DSQ_GLOBAL，不创建自定义 DSQ */
    /* 简化版本：所有任务都使用 global DSQ */
    bpf_printk("lhandoff sched_ext enabled\\n");
    return 0;
}

SEC("struct_ops/lhandoff_exit")
void BPF_PROG(lhandoff_exit, struct scx_exit_info *ei)
{
}

/* ========== fork tracepoint ========== */
SEC("tp_btf/sched_process_fork")
int BPF_PROG(handle_fork, struct task_struct *parent, struct task_struct *child)
{
    u32 parent_tgid = BPF_CORE_READ(parent, tgid);
    u32 child_tgid = BPF_CORE_READ(child, tgid);
    u8 *allowed;
    u8 val = 1;

    allowed = bpf_map_lookup_elem(&allowed_tgids, &parent_tgid);
    if (allowed) {
        bpf_map_update_elem(&allowed_tgids, &child_tgid, &val, BPF_ANY);
    }

    return 0;
}

/* ========== sched_ext ops 结构体 ========== */
SEC(".struct_ops.link")
struct sched_ext_ops lhandoff_ops = {
    .select_cpu     = (void *)lhandoff_select_cpu,
    .enqueue        = (void *)lhandoff_enqueue,
    .init           = (void *)lhandoff_init,
    .exit           = (void *)lhandoff_exit,
    .name           = "lhandoff",
};
