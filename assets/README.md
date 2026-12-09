# 墨径美术资源

所有成品以 **240×135 的真实运行画面**为判断依据。原图保留 alpha；固件运行时不解码 PNG、不量化，也不分配图集缓冲。

## 文件与用途

| 原画 | 内容 | 编译后 |
|---|---|---|
| `source/environment-atlas.png` | 雨渡、竹径、荒寺、雪路，2×2 | 每幅 384×192 |
| `source/character-atlas.png` | 行客、刀客、枪卫、重刃，6×4 | 普通 40×40，重刃 44×44 |
| `source/defense-skirmisher-atlas.png` | 行客防御、拾取、跃起、闪避、收刀、受伤；夜行客 | 每帧 40×40 |
| `source/hero-walk-atlas.png` | 八帧完整步态，4×2 | 每帧 40×40 |
| `source/landmark-atlas.png` | 渡口、枯柳、小祠、残碑、牌坊、钟架、雪檐、灯架 | 每幅 64×64 |
| `source/flora-atlas.png` | 四种梅树／梅丛，草、芦苇、小花、蕨草，4×2 | 梅树 64×64，其余 32×32 |
| `source/obstacles-atlas.png` | 四种低矮树桩／断木，六种石簇，5×2 | 木物 48×48，石簇 32×32 |
| `source/plum-sway-atlas.png` | 两种梅枝，每种四帧，4×2 | 每帧 64×64 |
| `source/hero-hop-atlas.png` | 屈膝、离地、收腿、伸腿、触地、恢复，3×2 | 每帧 40×40 |
| `source/title-*.png` | 八组题字 | 预栅格位图 |

`ART_PROMPTS.json` 与 `ART_PROMPTS_ENVIRONMENT.json` 保存原图的提示词与参考关系，透明背景修订见 `ART_REFINEMENTS.json`。图集由 AI 生成后加工，题字使用 Noto Serif CJK，许可见 `source/Noto-CJK-COPYRIGHT.txt`。

切片器使用整数比例网格，不假定图像服务严格遵守请求分辨率。植物与梅枝源图为 1774×887，障碍图集为 1983×793，人物短跳为 1536×1024。源图尺寸、网格、姿势尺度和最终原生剪影须一起检查。

## 步态与短跳

八帧依次为右脚触地、右支撑下沉、左腿经过、右支撑抬起、左脚触地、左支撑下沉、右腿经过、左支撑抬起。

- 周期 32 世界像素；每 4 像素进入下一帧。
- 行旅每逻辑步 1 像素，接敌与手动通常 2 像素；动画跟随实际位移。
- 行走帧共享水平根节点 0.53、地面基准 416/443、比例 0.932；不逐帧用不透明包围盒重新归一化。
- 停止、跳跃、出刀和受击不会继续按全局时间走路。

短跳六帧共享 0.5 水平根节点、0.932 缩放比例。两排分别使用 `478/512`、`463/512` 的地面基准，保留排内腿部变化。编译后预备、离地、触地、恢复帧的脚底均到 y=39；收腿帧到 y=34，伸腿帧到 y=37。

`compiled/walk-contact-sheet.png` 与 `compiled/hop-contact-sheet.png` 都来自实际索引数据还原，不是高清概念图。

## 层次与摆放

使用墨黑、湿石灰、灰青雾与旧象牙白；朱红留给衣带、危险提示与少量残幡，灯光为克制的旧金色。

地标和沿途物件先绘制，再由地面与人物覆盖。地标与植物不增加碰撞面；少量低矮树桩和石簇由游戏逻辑选为可跳障碍。编译器从量化后的 alpha 提取支撑面，渲染按实际接地行贴地。物件种类、位置在路段生成时固定，数组回收不改变外观。

梅枝采用四帧往返循环，相位来自平台的稳定标识。每棵可见梅树至多生成三个无分配的落瓣绘制点；花瓣是否显示及位置只由游戏 tick 与平台标识决定，LCD 和 UVC 因而可以读取同一帧。

## 编译

```sh
python tools/compile_assets.py
```

需要 Python 与 Pillow。已提供 `main/ink_assets.c`，普通固件构建无需此步骤。

流程是固定网格裁片、alpha 提取、固定缩放与对齐、离线色表量化、生成 C 常量与原生预览。角色提取保留主体连接轮廓；植物与石木保留整格 alpha，包括不相连的花瓣和枝叶。索引 0 透明，透明 RGB 不占有效色彩预算。

当前 96 张栅格的像素与调色板共 494,444 B。透明资源只输出 64 项色表，背景输出 128 项；素材使用 8 位索引与 RGB565 色表，保存在只读 Flash。编译器检查最大像素索引不超出色表，具体数量写入 `compiled/manifest.json`。

以下预览均由编译数据还原：

- `compiled/character-contact-sheet.png`
- `compiled/walk-contact-sheet.png`
- `compiled/landmark-contact-sheet.png`
- `compiled/environment-props-contact-sheet.png`
- `compiled/hop-contact-sheet.png`

修改题字时：

```sh
python tools/compile_assets.py --font /path/to/NotoSerifCJK-Regular.ttc
```

默认选择集合中的简体中文字体面；单字体 OTF 应调整脚本的 `index`。
