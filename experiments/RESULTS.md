# TS5410DN hardware results

Recorded from the operator's serial logs, 16 December 2026 UTC. Linux
7.4.0-rc6+, ARMv7 LPAE, four CPUs online, 4 GiB RAM, 262144 Linux pages.
Both builds reported AT_PAGESZ 16384.

| Test | Result |
| --- | --- |
| Memory probe | Boot test and 100 additional runs passed subpage, copy-on-write and mmap2 checks. |
| 40 TiB RAM loop | Boot test and 20 additional runs passed. The kernel reported 85899345920 sectors. All 11 patterns survived cache flush and readback via the loop device and backing file, including offsets across 16 and 32 TiB. |
| Kernel log filters | No matching faults reported. The memory filter matched the word “default”. Some loop capacity messages interleaved with serial output. |
| Watchdog | Operator confirmed that reset-nas restarted the board. |

The loop test used volatile storage. These runs do not establish ext4,
MD, SATA, DMA, power-loss recovery or long-term reliability. No physical
array was used.

## Local build SHA-256 values

These identify the archived builds. The serial transfers matched the file
sizes. The board did not independently verify SHA-256.

```
Memory probe
be2f21597e3e2b3ef2d3288cbba5f0d8dc076335ca7fca2c52d6113f973f27cd  zImage
632553a70bffbedd47a1865f617fb3a5105ae08549de797e13d8ec1db2dc27e3  alpine-ts5410dn.dtb
41ef771e11b133ca8696f461825b7f0d0ab966c901f7bb3e952ffb53c8151bc5  page-probe.uImage
Loop probe with reset-nas
0a261fc7bf59abfce99852dc69332022ffb1a284ba19af651fd590a260288fde  zImage
632553a70bffbedd47a1865f617fb3a5105ae08549de797e13d8ec1db2dc27e3  alpine-ts5410dn.dtb
910015441e76719b2321fb6b9b52c85ec9d5c54b18876597082ba127ca57e3d9  loop-probe.uImage
```
