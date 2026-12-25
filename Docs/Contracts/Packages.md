# 可选扩展包契约（`package.haniya`，`M4-A`）

代码：`Engine/Runtime/Packages`（描述与依赖）、`Engine/Cook/TypeScript`（把包的脚本变成工程的模块）、`Engine/Cook/ReleasePackages`（裁剪）、`Engine/Script/PackageApi` 与 `Lib/Package.js`（运行中的状态）。

## 1. 使用

```json
"packages": { "@haniya/some-package": "^1.0" }
```

写在 `project.haniya`，脚本中 `import { … } from "@haniya/some-package"`。`haniya describe packages [工程]` 列出能用的包、用途、接口文件与手册。

- **从哪里找**：先找工程的 `Packages/<任意名>/`，再找 `haniya` 旁边的 `packages/`。把引擎的包复制到工程里就能修改它，不影响别的工程。
- **版本写法**：`"*"`、`"1"`、`"1.2"`、`"1.2.3"`（只此一个）、`"^1.2"`、`"~1.2"`、`">=1.2"`。
- 导入了却没有写进 `project.haniya` 时，报错给出要添加的那一行。
- 找不到、版本不合、循环依赖、运行时包依赖构建包、同名重复、`abi` 不同，都在打开工程时报错，并写明是谁要求的。

## 2. `package.haniya`

```json
{ "format": 1, "name": "@me/kit", "version": "1.0.0", "summary": "一句话说明", "use": "runtime",
  "entry": "src/index.ts", "library": "my_kit", "abi": 8,
  "dependencies": { "@haniya/other": "^1.0" }, "license": "MIT", "licenses": ["LICENSE.txt"] }
```

| 字段 | 说明 |
| --- | --- |
| `name` | 就是脚本导入时写的名字；小写字母、数字与 `-_.`，可带 `@范围/` |
| `use` | `runtime` 随游戏发行；`build` 只制作静态内容，绝不进入发行版 |
| `entry` | TypeScript 入口，它所在的文件夹都属于这个包；`*.test.ts` 不进入工程 |
| `library`、`abi` | C++ 扩展（[Extensions.md](Extensions.md)），可省略平台后缀；`abi` 须等于引擎的版本 |
| `licenses` | 至少一个许可证文件，随使用它的游戏发行 |

`entry` 与 `library` 至少有一个。写错的字段名会报错。

**包可以自带素材**：`asset.font("@me/kit/fonts/icons.ttf")` 这样以包名开头的路径从包的文件夹读取，包自己与使用它的工程都能写。素材与工程自己的一样处理，只有真正声明过的才进发行版。包没有写进 `project.haniya` 时报错会说明。

## 3. 怎样进入游戏

- 被导入的包，其脚本转译成工程的模块 `dist/packages/<名称>/`，类型检查与工程代码一起进行，源码映射、编译成机器码、热重载与剥离都和工程自己的模块相同。包的源码改动后，`dist/` 视为过期。
- 只有被导入的包才载入 C++ 库；没有 `entry` 的包写进 `project.haniya` 就算使用。运行中途才开始导入带库的包时，重载报错并要求重新打开游戏。
- **发行版**：
  - 留下运行时包的库 `packages/<名称>/`，以及 `licenses/packages/` 中的许可证。
  - 没有被导入的包不带，并在 `released.notes` 说明；带了哪些写在 `released.packages`。
  - 构建包只留下它做出的内容。游戏运行时仍会用到它时（`load` 或 `dynamic` 内容、系统中的调用、它自己的系统），构建失败并给出源码行；旧的发行版不变。
  - 没有使用包的工程，发行内容不变。

## 4. 运行时包必须说明自己在做什么

入口调用一次 `definePackage`，否则转译失败：

```ts
definePackage("@me/kit", {
  state(question) { return { … }; },              // 能写成 JSON 的值；bigint 会变成文字，TypedArray 变成列表
  capture(ctx, keep) { return { … }; },           // 可选，与 restore 成对
  restore(ctx, kept, find) { … },
});
```

- `haniya v2` 的 `{ "op": "package", "name": "@me/kit", "question": … }` 在两步之间提问；`describe` 列出游戏使用的包。`question` 可以是什么由包的手册说明。实体有 64 位，JSON 的数装不下：回答里写成文字，提问里键名为 `entity` 的文字也会还原成实体再交给包，两边写法相同。
- `ctx.capture(…, { packages: true })` 把每个包保存的内容放进 `WorldState.packages`，`ctx.restore` 交还。`keep(实体)` 与 `find(…)` 在实体与存档指针之间转换，已不存在的实体得到 `null`。没有这个包时写进 `lost`，不报错。
- 与世界本身一样，包的状态在步末恢复，从下一步起生效。
- 存档要求内容能写成 JSON；只在内存中使用（如回滚）时没有这个要求。

## 5. 测试

- `PackageRules`：版本范围、依赖顺序、循环、冲突、工程自带副本优先、每一种写错的描述。
- `V2Packages`：真实工程使用三个包（C++ 运行时包、纯脚本包、构建包），覆盖缺少声明、状态查询、存取、包内改动与类型错误、发行版的裁剪与许可证、移走包之后运行，以及构建包被游戏使用时的报错位置。
- **未测**：Linux 上运行（留到 `M4-F`）。
