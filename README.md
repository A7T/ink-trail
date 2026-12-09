# 墨径

朋友送了我一块他自己打样的 [ESP32-S3 板子](https://oshwhub.com/cjia/wu-li-mi-yue) ，以为我会对 PicoKeys 感兴趣。实际上，我既没钱买 YubiKey ，也没有什么值得大费周章保护的数字资产。

所以我最开始想的是一个哲学问题： **一块拇指大的屏幕，凭什么占据人 30 秒的注意力？** 极客们把精力花在这上面，于是有了天气时钟、桌宠、小智等各种玩法。作为一个无趣的人，我对此既没有答案，也不作评价。

换个角度，一个 USB 设备还能有什么玩法？无非是假装 HID 、假装 CDC 、假装 Storage ，再不然就是 UVC 。可走到这一步，事情又绕回了原点。只要不想输出彩条凑数，我还是得想办法输出点有意思的画面。

在 AI 时代，什么算有意思？遍地都是 AI 生成的游戏。但这块硬件上只有两个按钮，而且我也不相信真有什么方法，能让人对一块插在 USB Hub 上的小板子爱不释手。所以它应该是“自动打怪”的。换言之，一场 **演出** 。

这个方向刚令人豁然开朗，很快又撞了墙：不管是贪吃蛇、俄罗斯方块，还是超级玛丽、魂斗罗，我都不知道怎么让程序自己通关。这里面肯定大有学问，比如强化学习什么的，而我只是个连什么叫“精灵”都不知道的门外汉。

所以我让 AI 做了个简单的像素横版游戏：侠客一路砍翻路上的所有敌人。就这样。

这是 **0.1** ，也是目前唯一公开版本。大概率以后也不会有更新了。

## 看一眼

网页版：[a7t.ink/ink-trail](https://a7t.ink/ink-trail) 。

`docs/` 里有一个网页版。它不是用 JavaScript 重新画一遍游戏，而是在浏览器里启动 ESP32-S3 的 mask ROM、bootloader 和这份仓库里的真实固件，再把 ST7789 的像素送回页面。模拟器在本机标签页运行。

```sh
npm run dev
```

打开 `http://localhost:7100/` 。也可以把 `docs/` 放到任意静态 HTTP 服务器上；不要直接双击 HTML ，WebAssembly 和 Worker 需要 HTTP 。

游戏自己会打。左／右方向键或页面按钮可以临时接管行走，同方向双击会尝试跳跃，墨势满时同时按两键可以出招；松手片刻后又交还给 AI 。网页里的“重新开局”会重新启动整颗虚拟芯片。

## 刷到板上

需要 ESP32-S3FH4R2 、ST7789 240×135 ，以及上面那块板子的引脚连接。完整 LCD 镜像写入 `0x0` ：

```sh
python -m esptool --chip esp32s3 --port /dev/cu.usbmodemXXXX \
  --baud 460800 write_flash 0x0 firmware/ink-trail-lcd-0x0.bin
```

把串口名换成自己的。想让电脑把它认成 **Ink Trail Camera** ，则刷 `firmware/ink-trail-uvc-0x0.bin` ，仍然写 `0x0` 。UVC 版保留本机 LCD ，目标输出为 320×240 MJPEG / 8 fps ；网页模拟器使用普通 LCD 版，不模拟 USB 摄像头。

## 自己构建

用 ESP-IDF 5.5.6 ，在仓库根目录执行：

```sh
. "$IDF_PATH/export.sh"
idf.py -B build-lcd build
idf.py -B build-uvc -DINK_TRAIL_UVC=ON build
```

普通构建不需要 Python 图像库，生成好的素材数组已经在 `main/ink_assets.c` 。只有修改原画后才需要：

```sh
python tools/compile_assets.py
```

游戏逻辑、渲染、素材和板端代码分别在 `main/ink_game.c` 、`main/ink_render.c` 、`main/ink_assets.c` 、`main/board_main.c` 。原始图集与编译后的像素在 `assets/` ，UVC 模块在 `extras/ink_video/` 。没有章节终点，也没有存档；断电就重新走一遍。

## 验证

```sh
tests/run-host.sh
tests/run-uvc-host.sh
```

宿主测试不替代实板测量。LCD 颜色、真实帧率、按键接线和 USB 视频表现，终究还是要看那块小板的。

浏览器部分使用 [esp32sim](https://github.com/mikroverk/esp32sim) ，固定在上游提交 `8dcd53af5cbbe26397c8e7565c76733463dbd0bf` ，只加了这块板子的 ST7789 与两键模型；补丁在 `tools/esp32sim-board.patch` 。mask ROM 来自乐鑫 `esp-rom-elfs 20260528` 。第三方许可见 `licenses/` 。
