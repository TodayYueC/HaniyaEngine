# D-007 · v2 嵌入式 JS 运行时选型（QuickJS-ng）与项目契约

**状态**：已批准生效 · 2026-12-17 · 依据 [D-006](D-006-OpenCoreAndTypeScript.md) 与 [ImplementationPlan.md#m1](../ImplementationPlan.md#m1) `M1-A` 实测定稿。

---

## 1. 决策结论

1. **嵌入式 JS 运行时**：锁定 **`QuickJS-ng v0.18.0`**（MIT 许可证，仅编译 `dtoa.c`、`libregexp.c`、`libunicode.c`、`quickjs.c` 四个核心 C 文件，**不编译 `quickjs-libc.c`**，零 OS/文件/网络/进程逃逸，零额外第三方依赖）。
   - 归档地址：`https://codeload.github.com/quickjs-ng/quickjs/tar.gz/refs/tags/v0.18.0`
   - SHA-256：`28bcd89aa3683fd2a946537e5ce3f11cc46b5cbf3383c7561aaef3df5ff9f1dd`
   - 默认构建不默认引入 V8；运行时头文件 `quickjs.h` 严格隔离在 `Engine/Script/` 私有实现内，严禁泄漏至公开头。
2. **TypeScript 转译链与 `.d.ts` 单一来源**：
   - **静态类型门禁**：`tsc --noEmit --strict`（官方 `typescript` 开发工具链）作为 AI 与开发者改完代码后的权威类型检查入口。
   - **开发/构建期转译**：首选 **`esbuild`**（MIT，毫秒级转译 `.ts → ES2020+ ESM .js` + source map），在未安装 `esbuild` 的环境可无痛回退为 `tsc` 直接输出 ES2020+ ESM `.js`（共用同一份 `tsconfig.json`）。
   - **发行边界**：引擎运行时 `Engine/Script/` **只消费标准 ES2020+ ESM `.js`**；发行 `player` 与游戏包**绝不携带** `tsc`、`esbuild`、Node.js 或 `.ts` 源码。
   - **单一来源 `.d.ts`**：`Engine/Script/Schema.cpp` 维护唯一内置 API、核心组件、用户组件与 `content::Registry` 算子元数据表，同时生成 `@haniya/engine` `.d.ts` 与 `describe()` JSON，运行时边界校验直接共享同一类型定义，杜绝文档、类型声明与运行时漂移。
3. **64 位 `EntityHandle` 与 64 位种子安全编码**：
   - **严禁**通过精度仅 $2^{53}-1$ 的 JS `number` 传递实体句柄或 64 位种子；C++ 边界严格校验 `JS_IsBigInt` + 64 位精确往返（`JS_IsStrictEqual`），收到 `number`、负数（非挂起令牌）或 $\ge 2^{64}$ 值立即 fail-fast 报错。
   - TypeScript 契约采用 branded `bigint`：
     ```ts
     declare const EntityBrand: unique symbol;
     export type EntityId = bigint & { readonly [EntityBrand]: "EntityId" };
     export type Seed64 = bigint;
     export const NULL_ENTITY = 0n as EntityId;
     ```
   - 编码规则：实体句柄打包为 `uint64_t = (uint64_t(generation) << 32) | uint64_t(slot)`（与 `Engine/Base/include/haniya/base/Digest.hpp` 中 `hashValue(EntityHandle)` 一致；`world` 由所属 `ScriptHost` 隐式绑定；`0n` 表示空实体；`generation == 0 && slot != 0` 视为非法拒绝）。单步内的 `world::Pending` 临时创建令牌编码为负 `int64_t` `bigint`（`-1n, -2n, ...`），跨步后自动失效并报 `handle.stale`。批量列视图使用 `BigUint64Array`。
4. **最小 v2 `project.haniya` 清单与 C++20 扩展版本化 C ABI 草案**：见第 4、5 节（分别在 `M1-C` 与 `M1-D` 落地实现）。

---

## 2. `M1-A` 实测原始数据与异常用例

试验源码：[Tests/Trials/JsTrial.cpp](../../Tests/Trials/JsTrial.cpp)、[cmake/JsTrial.cmake](../../cmake/JsTrial.cmake)（`HANIYA_JS_TRIAL=OFF` 默认关闭，不污染默认构建）。

### 2.1 汇总对比

| 指标 | Windows MSVC 2022 Release | WSL Debian 12 GCC 12.2.0 `-O2` | 说明 |
| --- | ---: | ---: | --- |
| 基线可执行体积（`JsTrialBaseline`） | 261,120 B | 17,744 B | 相同 C++ 入口、不含 QuickJS-ng |
| QuickJS-ng 可执行体积（`JsTrialQuickJs`） | 1,308,160 B | 1,274,304 B | 静态链接 4 个核心 C 文件（未 strip） |
| **体积增量** | **1,047,040 B（1.00 MiB）** | **1,256,560 B（1.20 MiB）** | 满足轻量化目标（远小于 V8 15–40+ MiB） |
| 空 VM 内存（`emptyVmBytes`） | 97,424 B（95.1 KiB） | 106,952 B（104.4 KiB） | `JS_ComputeMemoryUsage.malloc_size` |
| 加载模块后内存（`vmBytesLoaded`） | 101,424 B（99.0 KiB） | 111,192 B（108.6 KiB） | 10k 批更新后保持不变（零泄漏） |
| 冷启动耗时（300 次均值） | **159.01 µs** | **88.34 µs** | 新建 Runtime + Context + ES 模块编译求值 |
| **1 万实体 TypedArray 批更新（Float64，100 tick 均值）** | **1.066 ms** | **0.703 ms** | 对照 [D-001](D-001-GameLanguage.md) 同口径 `LanguageTrial` Lua 5.4 的 `~0.83 ms/tick`（5 次 `0.814–0.857 ms`）略慢约 28%，结合 TS 生态与 C++ 扩展逃生舱选型结论不变 |
| **1 万实体 TypedArray 批更新（Float32，100 tick 均值）** | **1.157 ms** | **0.628 ms** | 含 `JS_DetachArrayBuffer` 与有限值校验 |
| 校验和（`checksum`） | `127808` | `127808` | 跨平台跨编译器完全一致 |
| 许可证与传递依赖 | MIT，仅 C11 + Win32 | MIT，仅 C11 + `libm` + `pthread` | 不编译 `quickjs-libc.c` |

> **诚实口径**：本地 Linux 数据采集自 WSL1 Debian 12（GCC 12.2.0），原生 Ubuntu 24.04 由 GitHub Actions `.github/workflows/native.yml` 覆盖验证；本次未在原生 Linux 硬件上单独实测。

### 2.2 异常与边界用例（双平台全通过）

- **64 位精度实测**：`highHandle = (0x12345678ull << 32) | 0x9ABCDEF1ull`（$> 2^{53}$）、`0xFFFFFFFFFFFFFFFFull`、`seed = 0xFFFFFFFFFFFFFFFDull` 通过 `JS_NewBigUint64` / `JS_ToBigUint64` 与 `BigUint64Array` 逐位精确往返（`handle64Exact: true`）；同值转 `double` 确认丢精度（`numberLosesPrecision: true`）；传入 JS `number` `42.0` 被严格拒绝（`rawNumberRejected: true`）。
- **语法错行列定位**：错误 ES 模块返回 `SyntaxError: invalid destructuring target (at broken.js:3:11)`。
- **预算与隔离**：死循环被 `JS_SetInterruptHandler` 截断（`interruptTriggered: true`）；超限分配被 `JS_SetMemoryLimit` 截断（`memoryLimitTriggered: true`）；无限递归在 `JS_SetMaxStackSize(256 KiB)` 处抛出可捕获异常、不触发 MSVC 1 MB 原生栈溢出（`stackLimitTriggered: true`）；出错 VM 销毁后旧 VM 继续正常步进（`oldKeepsRunning: true`）。

### 2.3 原始输出与复现命令

Windows MSVC 2022 Release：
```powershell
cmake -B build-c4 -DHANIYA_JS_TRIAL=ON
cmake --build build-c4 --config Release --target JsTrialBaseline JsTrialQuickJs --parallel 9
.\build-c4\Release\JsTrialBaseline.exe
.\build-c4\Release\JsTrialQuickJs.exe
cmake -B build-c4 -DHANIYA_JS_TRIAL=OFF
```
原始 JSON：
```json
{"runtime": "baseline", "executableBytes": 261120}
{"runtime": "quickjs-ng", "version": "0.18.0", "executableBytes": 1308160, "emptyVmBytes": 97424, "vmBytesLoaded": 101424, "vmBytesAfterBatch": 101424, "startUs": 159.014, "tickMs10k": 1.06647, "tickMs10kF32": 1.15734, "checksum": 127808, "handle64Exact": true, "numberLosesPrecision": true, "rawNumberRejected": true, "syntaxError": "SyntaxError: invalid destructuring target (at broken.js:3:11)", "interruptTriggered": true, "memoryLimitTriggered": true, "stackLimitTriggered": true, "oldKeepsRunning": true}
```

WSL Debian 12 GCC 12.2.0 `-O2`（在 `/tmp/haniya-gcc-jstrial` 中编译，不污染仓库）：
```json
{"runtime": "baseline", "executableBytes": 17744}
{"runtime": "quickjs-ng", "version": "0.18.0", "executableBytes": 1274304, "emptyVmBytes": 106952, "vmBytesLoaded": 111192, "vmBytesAfterBatch": 111192, "startUs": 88.3447, "tickMs10k": 0.702833, "tickMs10kF32": 0.628267, "checksum": 127808, "handle64Exact": true, "numberLosesPrecision": true, "rawNumberRejected": true, "syntaxError": "SyntaxError: invalid destructuring target (at broken.js:3:11)", "interruptTriggered": true, "memoryLimitTriggered": true, "stackLimitTriggered": true, "oldKeepsRunning": true}
```

---

## 3. 为什么不采用其他候选

- **V8**：静态增量 15–40+ MiB、GN/Ninja 构建链过重，与轻量化目标及无外部 SDK 构建纪律冲突。
- **Hermes**：构建链较重；QuickJS-ng 在 1 万实体 TypedArray 批更新下已达 0.63–1.07 ms，无需引入额外复杂度。若未来出现性能瓶颈，因 `quickjs.h` 完全隐藏于 `Engine/Script/` 内部，可在零改动 TS 业务代码的前提下替换运行时。

---

## 4. 最小 v2 `project.haniya` 清单契约（`M1-C` 落地）

```json
{
  "format": 2,
  "id": "11111111111111111111111111111111",
  "name": "Starter",
  "version": "0.1.0",
  "entry": "dist/main.js",
  "source": "src/main.ts",
  "tickHz": 60,
  "window": { "title": "Starter", "width": 1280, "height": 720, "resizable": true },
  "modulesDir": "dist",
  "shadersDir": "Shaders",
  "assetsDir": "Assets",
  "fonts": { "default": "fonts/NotoSans-Regular.ttf" },
  "sounds": { "ping": "Sounds/ping.wav" },
  "extensions": []
}
```

- `format` 必须为 `2`（区分旧 v1 `scene.json`）；`id` 必须为非零 32 位小写十六进制 `ProjectId`；所有相对路径必须干净、无 `..`、无反斜杠且不越出工程根目录；`entry` 必须指向存在的 ES2020+ `.js` 入口文件。

---

## 5. 项目级 C++20 扩展版本化 C ABI 草案（`M1-D` 落地）

纯 C11 边界头 `haniya/ext_abi.h`（规避跨编译器/Debug-Release STL ABI 差异），辅以头文件-only C++20 包装 `haniya/ext.hpp`：

```c
#define HANIYA_EXT_ABI_VERSION 1u

typedef struct HaniyaHostApi {
    uint32_t abi_version;
    uint32_t struct_size;
    int32_t (*register_ts_function)(void* host, const char* name, const char* dts_sig,
                                    int32_t (*fn)(void* user, const double* args, uint32_t argc, double* out),
                                    void* user);
    int32_t (*register_operator)(void* host, const char* name, uint32_t version, void* desc);
    void (*log)(void* host, int32_t level, const char* message);
    void* host_ctx;
} HaniyaHostApi;

typedef struct HaniyaExtensionDesc {
    uint32_t abi_version;
    uint32_t struct_size;
    const char* name;
    const char* version;
    const char* license;
} HaniyaExtensionDesc;

/* 扩展动态库必须导出的入口符号；返回 0 成功，非 0 失败并拒绝加载。 */
typedef int32_t (*HaniyaExtensionRegisterFn)(const HaniyaHostApi* host, HaniyaExtensionDesc* out_desc);
typedef void (*HaniyaExtensionUnregisterFn)(void);
```
