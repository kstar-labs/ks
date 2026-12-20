# ks AI coding notes

When modifying ks host ops, read [skills/ks-host-ops/SKILL.md](skills/ks-host-ops/SKILL.md)
and the package's `host_contract.toml` first.

Do not hand-edit generated host ops tables. Required host symbols are fixed by
`host/ks_host_ops.h`; optional memory/task symbols have weak kproc defaults in
`kpm/ks_host_defaults.c`. Run the ks tests and, for consumer kernels, `kpm build`
after changing the contract or defaults.
