# HaniyaEngine 编辑器设计与交互规范

**轻量而不简陋，精致而不浮夸，专业而不繁琐。**

这是编辑器的长期产品约束。新增功能必须同时回答两个问题：人如何用最少的操作完成它，Agent 如何在不启动交互界面的情况下完成同一件事？界面应让人随时接管，而不是要求人在屏幕前替机器逐项确认。

## 一份提案，两种入口

项目数据和操作定义优先于 UI。命令接收对象 ID、属性值和版本，不接收屏幕坐标或面板路径来代替编辑意图。界面负责选择、直接操纵、预览、发现和纠错。脚本或 Agent 负责组合批量操作。两者共同使用 `Session` 和引擎事务，不另存一份编辑器专属场景。

以灯塔为例，`Samples/Harbor.review.json` 是**同一份可运行的编辑提案**：

```sh
haniya session Samples/Harbor.json Samples/Harbor.review.json
haniya editor-shot Samples/Harbor.json review.png --review Samples/Harbor.review.json
haniya edit Samples/Harbor.json --review Samples/Harbor.review.json
```

第一条完全无窗口，返回变更前后值、局部与世界空间查询、选中对象和磁盘版本，不落盘。第二条在隐藏的图形上下文中绘制审查结果，不启动交互循环。第三条由人检查。按住 **Hold for original** 对照原场景，松开恢复候选场景；可以先试玩。**Keep edits** 保留为一步可撤销修改，不代表写盘；**Reject** 回到原状态。无人值守时显式使用 `session … --save`。失效版本或无效资源不允许覆盖原场景。

不根据面板显示与否改变命令语义。不要把自动化测试建立在截图后猜按钮坐标上；要分别验证命令结果、交互映射、渲染结果。

## 布局与信息层级

- 唯一产品名为 **HaniyaEngine**。应用图标只在系统窗口、任务切换与可执行文件入口出现。主界面不放品牌标识、欢迎语、宣传性标题或装饰插画。
- 从上至下：菜单、紧凑工具栏、停靠工作区、状态栏。全局命令在菜单可发现；工具栏只放高频操作。运行、暂停、单步位置固定，避免模式切换后控件跳动。
- 默认左侧层级、中间视口、右侧检查器。下方资产和控制台共享剩余宽度。场景占主要面积。层级展示创作关系，不改变渲染顺序；检查器从局部变换到外观、物理、动画按需展开。
- 视口是内容区，不是编辑按钮的背景。场景按宽高比适配，控件按窗口像素绘制。直接操纵手柄使用线、端点和留白，不使用大三角箭头、粗描边或永久字母圆牌。移动用圆端点，尺寸用方端点，旋转用细环；悬停才强化轴提示。
- 拖动标签在主窗口内拆分、合并、浮动；拖动边界调整比例。双击浮动标题折叠。Window 菜单恢复关闭的面板或重置默认布局。Ctrl+Space 临时放大视口，恢复时不重建布局。个人配置只保存到 Windows `%LOCALAPPDATA%/HaniyaEngine/layout-v1.json` 或 Linux `$XDG_CONFIG_HOME/HaniyaEngine/layout-v1.json`（缺省 `~/.config`），不进项目或发行包。

## 视觉和组件契约

以 `Apps/Studio/Ui.hpp`、`Ui.cpp` 的语义色与控件为单一来源。全局主题只初始化一次，面板不得各自覆盖全局主题。新增图标必须有真实操作、包括键盘等价操作的悬浮提示及不可用状态。

- 深色面板 `#27292E`，工具栏与分组 `#303339`，输入底色 `#1F2125`，细分隔线 `#1E2024`。正文 `#DBDEE4`，次级信息 `#969DA9`。选择背景 `#304E70`，焦点 `#63A5F5`。强调色用于定位，不铺满整个面板。错误和状态必须同时有文字，不只靠颜色。
- 以 4 px 为间距基准，面板内边距约 8 px，字段和树行高 22–23 px，工具栏高 35 px、状态栏高 23 px。常用图标约 16 px，点击区域 28×26 px。面板直角相邻；输入框和弹出框圆角最多 2 px。不用厚投影、卡片套卡片或大面积渐变。
- 优先使用系统 UI 字体和平台可用的中文补充字形。不打包系统字体。正文按原生窗口像素排版，不把整张界面纹理拉伸放大。长名称裁剪后悬停展示，不允许侵入相邻字段。
- 共享 `ui::tool`、`ui::icon`、`ui::hint`、`ui::fold`、`ui::combo`、`ui::chevron` 和 `ViewArea`。停靠构造逻辑只在 `Layout` 中使用内部 API。平台事件、剪贴板、窗口图标和字体由 `Platform` 负责。运行时不得链接编辑器组件。

## 交互规则

- 文本输入、弹窗、拖动中的控件优先接收事件。搜索框中的 Delete、R、空格不得穿透成删除、旋转或播放。Esc 优先取消当前操作，其次退出预览或最大化，最后清空选择。关闭有修改的场景必须提供取消、放弃和保存。
- 一次连续调整对应一次撤销。检查器拖动实时预览，Shift 精调，Ctrl+单击精确输入，右键复制、粘贴或复位。数值输入及资源绑定共用场景校验。变换手柄按 Ctrl 临时吸附，工具栏可锁定吸附。
- 层级和视口共享对象 ID。拖动层级节点重新挂接，拖到场景根解除挂接；保持世界位置和朝向。拒绝循环和维度冲突。右键命令作用于明确的目标，不依赖上一次点击的对象。
- 资产浏览器以场景所在目录为边界，按需生成 PNG、GLB 缩略图。图集替换必须清除不兼容的动画。资源加载失败时保留原对象与历史；错误进入控制台，状态栏给出简短反馈。
- 预览运行独立模拟副本，不修改作者数据。F6 暂停，F7 固定单步。工具运行失败应退出预览并允许继续编辑。

## 变更验收

每个新面板都要验证停靠、窄宽度、关闭与恢复、输入焦点、撤销及无窗口等价操作。使用 `editor-shot` 检查 2D、3D、审查三种状态，测试普通与错误路径。在开启 `HANIYA_GRAPHICS_TESTS` 的构建上运行 `Studio`、`Panels`、`Proposals`、`Graphics` 与 `Export`。还需人工检查系统缩放、触控板、不同字体、长时间操作和多台显示器；自动截图不能代替这些验收。

## 参考与取舍

参考 [Unreal 的编辑器信息分层](https://dev.epicgames.com/documentation/unreal-engine/unreal-editor-interface)、[Unity 的工作区管理](https://docs.unity3d.com/Manual/CustomizingYourWorkspace.html)与[属性编辑](https://docs.unity3d.com/2022.3/Documentation/Manual/EditingValueProperties.html)、[Godot 的底部面板与场景组织](https://docs.godotengine.org/en/stable/getting_started/introduction/first_look_at_the_editor.html)、[Blender 的区域操作](https://docs.blender.org/manual/en/latest/interface/window_system/areas.html)与[精细输入](https://docs.blender.org/manual/en/latest/interface/controls/buttons/fields.html)。采用这些工具已验证的操作习惯，不复用其图标、品牌或布局素材。HaniyaEngine 自己的核心交互是可在后台执行、在视口比对、再由人整体接受或撤回的一笔操作。
