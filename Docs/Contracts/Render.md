# R06 · 网格、材质、灯光与实例

位于 `haniya_render`，头文件为 `Resources.hpp` 和 `Components.hpp`，只链接 [World](World.md)，属于基础构建，不含图形后端。生成网格、导入模型和脚本创建的资源都使用同一套描述和校验。约定来自 [A11](../Architecture.md#a11)。

## 描述

**网格**。`MeshData` 是带索引的三角形：
- 位置必填；法线、UV 和线性颜色可选，给出时数量必须与位置相同。
- 索引为 32 位，数量是 3 的倍数。
- 子网格是一段索引范围加材质槽，槽号小于 8；不给子网格时，全部索引使用槽 0。
- 约定 +Y 向上、-Z 向前，逆时针为正面。

`validate` 的错误路径指向具体元素，例如 `mesh.indices[7]: index 9 is outside 4 vertices`、`mesh.uvs: has 3 entries for 4 positions`。另有两个工具函数：`computeNormals` 按面积加权生成平滑法线，退化顶点取 +Y；`bounds` 计算包围盒。

**纹理**。`TextureData` 支持 RGBA8 和 R8，可设 sRGB 标记、过滤和环绕方式。宽高为 1–16384，像素字节数必须等于宽 × 高 × 通道数。

**材质**。`MaterialData` 为金属度–粗糙度 PBR：
- 基础色（线性，带直通 alpha）和基础纹理；
- 金属度、粗糙度；
- 自发光、法线纹理；
- 不透明、遮罩或混合模式，以及裁剪阈值、双面开关。

数值超出 0–1 或非有限值都会被拒绝。

## 资源

`Resources` 用槽位代次句柄（`MeshHandle`、`TextureHandle`、`MaterialHandle`）管理资源。

**事务**。资源只能通过 `begin()` 得到的事务创建：
- 事务内创建的资源可在同一事务内引用，例如材质引用刚建的纹理。
- 提交前，其他地方查询这些资源会返回“not committed yet”。
- `commit()` 后全部生效。
- `rollback()` 或事务析构时，按逆序释放全部资源和字节预算，槽位代次加一，回滚过的句柄永远不会再命中新资源。
- 单个创建失败不影响事务中已建的资源，由调用方决定提交还是放弃。

**限额**。`Limits` 限制总字节数、单个网格的顶点数和每类资源数量，超出返回 `counter.exhausted`。

**释放**。`release` 释放单个资源。纹理仍被存活材质使用时返回 `schedule.conflict`，并给出材质名。网格的 `version` 供设备缓存判断数据是否变化，替换网格和渲染快照见 [Frame](Frame.md)。

## 组件

`install(world)` 注册以下三个组件。灯光和镜头的朝向取自 `core.Transform`：局部 -Z 为前、+Y 为上。

- **`core.MeshInstance`**：网格句柄、每个材质槽的材质、色调（实例唯一的颜色差异）、层掩码、是否投射阴影、是否可拾取。
- **`core.Light`**：平行光、点光或聚光；线性颜色、强度、范围，以及聚光的内外半角。
- **`core.Lens`**：透视或正交投影；垂直视角、正交高度、近远平面和可见层掩码。

`validate(instance, resources)` 要求网格存活，且网格用到的每个材质槽都有存活材质，错误路径如 `core.MeshInstance.materials[2]`。灯光要求非负颜色和强度、点光与聚光范围大于 0、`0 <= inner <= outer < pi/2`。镜头要求 `0 < near < far`，并且至少看见一层。

## 导入

完整构建中的 `importModel(根目录, 相对路径)`（`Graphics/ModelImport`）把现有 glTF / OBJ 读取结果转成 `ModelData`：
- 恢复源单位尺寸并以包围盒中心为原点；
- 合并相同顶点；
- 把 sRGB 顶点色转为线性颜色，并给一个白色材质。

路径越出根目录或文件不存在时返回错误，不抛异常。正式的规范化导入器在阶段 4 的 C02 重写。

## 验证

运行 `ctest --test-dir build-leaf -C Release -R "^Render$" --output-on-failure`。RenderTests 覆盖：
- 各类非法网格、纹理和材质；
- 法线和包围盒；
- 事务提交、回滚与跨事务引用；
- 代次复用、使用中的纹理、字节和顶点限额；
- 组件校验，以及每步提交通知。

完整构建另有 `Street` 测试：同一个 Lua 模块生成带车道线子网格的道路，导入并三次放置 `Models/lodge.glb`，添加平行光和镜头，下一步再读回实例。在资源已经建好之后，再注入以下任一错误，世界和资源都必须恢复为空：
- 非法索引、位置长度、UV 长度、子网格越界；
- 缺失或越界的模型路径；
- 把材质当网格传入、缺少材质槽；
- 非法材质、纹理、灯光或镜头；
- 整组命令提交失败。
