# fjson — 批量浮点数组的最短往返 JSON 序列化

把双精度 / 单精度浮点数组序列化成符合 RFC 8259 的 JSON 数组文本，
数字之间只有逗号、没有空白。每个数字都用能**逐位读回原数**的最少十进制位。

- 双精度版式以 ECMA-262 `Number.prototype.toString` 为准（如
  `0.1+0.7 → 0.7999999999999999`、`5e-324`、`1e+21`、负零写成 `0`）。
- 单精度用同样的版式风格，十进制位取“读回仍是原单精度数”的最少位；
  同位数候选中取最接近真值的那个。
- NaN / Infinity 不能写成 JSON：报告数组中**最靠前**的坏数位置，不留半截文本。
- 单个数连逗号最多 26 字节（双精度）/ 17 字节（单精度）。缓冲不够时
  返回所需字节数，绝不越界写。

## 目录

| 路径 | 作用 |
| --- | --- |
| `include/fjson.h` | 公开 API |
| `src/short.h` | 最短往返核心（Swtch “simple and fast” 算法的 C 移植） |
| `src/ryu_double.c`, `src/ryu_float.c` | 位型拆解 + 尾零剥离 + ECMA 版式 |
| `src/ecma.h` | 整数转 ASCII、指数/小数版式 |
| `src/dump.c` | 单线程数组序列化、缓冲契约、整数/价格快速路径 |
| `src/dump_mt.c` | 两遍分块的多线程序列化 |
| `tools/gen_tables.py` | 生成 128 位 10 的幂表（与 Go 1.27 表逐字节一致） |
| `generated/pow10_table.h` | 生成产物，696 项、约 11 KB |
| `tests/` | 边界、大规模往返、并发/契约、跨实现对照 |
| `bench/` | 吞吐与小调用延迟基准 |
| `tools/fjson_cli.c` | 命令行前端 |

## 算法

核心是 [Swtch “Floating-Point Printing and Parsing Can Be Simple And
Fast”](https://research.swtch.com/fp) 的定点算法（Go 1.27 `internal/strconv`
采用同一算法）。它把尾数左对齐到 64 位，用一张归一化到 2^128 的 10 的幂表，
通过两次 64×64→128 乘法求出该二进制值在当前十进制尺度下的舍入上下界，再在
“能否去掉一位”的判断里取最短结果。次正规由专门的指数分支覆盖。

`tools/gen_tables.py` 用精确有理数重新推导每一项，并在检测到 Go 源码时
逐字节比对 `internal/strconv/pow10tab.go`，保证查表常量与经过充分验证的
实现完全相同。

## 构建与测试

```sh
make            # 生成表并构建 build/libfjson.a
make test       # 边界 + 数百万随机往返 + 并发/缓冲契约
make crosscheck # 与 Go strconv 跨实现对照（需要 Go）
make bench      # 吞吐 / 延迟基准
make build/cli  # 命令行工具
```

编译器默认开启 `-O3 -march=x86-64-v3 -flto`；在更老的 CPU 上可在
`make CFLAGS=...` 覆盖。

### 公开 API 摘要

```c
int fjson_dump_d64(const double *v, size_t n,
                   char *buf, size_t buf_size,
                   size_t *out_len, size_t *bad_index);
int fjson_dump_f32(const float *v, size_t n,
                   char *buf, size_t buf_size,
                   size_t *out_len, size_t *bad_index);
/* 以及 *_mt 多线程版本，线程数为最后一个参数 */
```

返回 `FJSON_OK` / `FJSON_E_NAN` / `FJSON_E_INFINITY` / `FJSON_E_RANGE`。
缓冲容量上界可用 `FJSON_D64_BUF_CAP(n)` / `FJSON_F32_BUF_CAP(n)` 预分配；
传入该容量时走单遍直写快速路径。

## 多线程模型

`fjson_dump_*_mt` 先按线程切分连续区间，第一遍校验坏数并统计每段精确长度，
前缀和得到各段起点后，第二遍各线程只写自己那段互不重叠的输出区。因此：

- 输出是一整块连续文本，**字节与单线程结果完全相同**、次序一致；
- 每线程除小栈帧外不做堆分配；
- 坏数位置在各段结果里取最小值，与线程数无关。

## 已验证的正确性

- 任务点名的全部示例字符串逐字匹配；
- 双精度/单精度各数百万随机位型 + 全部单精度次正规往返成功；
- 2 的所有整数次幂及其两侧邻数、最大/最小正规与次正规；
- 近 3000 万个值与 Go `strconv` 跨实现零偏差；
- NaN/Infinity 位置契约、缓冲越界守卫、多线程隔离与字节一致性。
