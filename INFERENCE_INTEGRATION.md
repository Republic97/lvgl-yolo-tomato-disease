# 阶段三：LVGL 检测与性能测试接入说明

## 本轮功能

- 右侧“检测结果”面板背景透明，显示页面底色，并采用与左侧预览窗相同的灰色 2 像素边框、12 像素圆角。五类名称左对齐、数量右对齐；分隔线下方显示“检测耗时”和“平均推理耗时”。
- 点击“推理/恢复”：停止采集，检测最后一个完整采集帧，显示带框图像、各类数量和本次完整检测耗时。再次点击恢复实时预览，清空本次检测结果。
- “性能测试”已接通：对同一冻结帧执行 10 轮预热、50 轮正式测试，同一 Session 重复使用。按钮显示进度，完成后仅更新平均推理耗时，其他指标与逐轮原始耗时保存为 CSV。
- 测试可从实时预览或已经冻结的检测结果启动。完成后保持冻结画面，点击“推理/恢复”恢复预览。最近一次完成的平均推理耗时在本页内保留，新的性能测试开始时重置。
- 后台执行检测或测试时暂时禁用两个任务按钮和方向按钮；返回按钮仍可使用。退出时请求取消并等待线程退出，再释放摄像头和图像资源。性能测试中断时尽量保存已完成轮次，标记为取消或失败。

## 图像和推理流程

```text
libcamera-vid：640×480 YUV420P，已旋转 180°
  ├─ 实时预览：FFmpeg 缩放/转换 → 512×384 RGB565 → LVGL
  └─ 单次检测：保存最后一个完整的 640×480 原始帧
       → FFmpeg 转为 BGR888，沿用预览的 full-range BT.601 配置
       → OpenCV Letterbox：上下各补 80 像素，填充值 114，得到 640×640
       → RGB、除以 255、NCHW FP32 Tensor [1,3,640,640]
       → ONNX Runtime CPU Session::Run
       → 解析 [1,9,N] 输出、分类别 NMS
       → 将坐标去除补边并映射回 640×480 原图、绘制框和标签
       → 缩放为 512×384，转换 RGB565LE → LVGL 主线程显示
```

检测使用采集分辨率的原始数据，不经过 512×384 RGB565 预览图。原始帧与对应预览帧在同一次互斥锁保护下发布，停止采集后复制快照，避免画面与检测对象不一致。

参数固定为 `conf=0.25`、`IoU=0.7`，按类别执行 NMS，最多保留 300 个检测框。NMS 前保留浮点坐标，不提前裁剪。标签为类别英文名加两位小数置信度，实心底色、靠近框左上角，空间不足时画到框内。按置信度从低到高绘制，优先让高置信度标签可见。

类别顺序与训练 YAML 一致：早疫病、健康、晚疫病、潜叶虫损伤、叶霉病。

## 线程与时间含义

- `page_pic.c`：仅在 LVGL 主线程创建/操作控件，定时检查推理结果。
- `camera_preview.c`：采集线程保留最新原始帧及预览帧。
- `yolo_inference.cpp`：通过 C 接口接收快照，后台线程进行模型加载、预处理、推理、后处理和绘图，不调用 LVGL。
- 模型在当前页面第一次推理时加载，同一页面后续推理复用同一个 `Ort::Session`；退出该页面时释放，重新进入页面会重新创建。
- ORT 采用 CPU，`intra_op_num_threads=4`、`inter_op_num_threads=1`。本轮没有进行线程数性能选择。
- “检测耗时”从开始处理内存中的 YUV 帧，到带框 RGB565 图像准备完成，包含预处理、Tensor 构建、Run、解析/NMS/统计和绘图/缩放/色彩转换。排除取帧、队列等待、模型加载、界面刷新与 CSV I/O。
- “平均推理耗时”仅为正式 50 轮同步 `session.Run()` 耗时的算术平均值；10 轮预热不参与汇总。首次单次检测没有自动预热，其结果不能等同于预热后的平均值。
- 单次检测和测试的端到端耗时调用同一个处理函数，采用同一计时范围。性能测试不会缓存预处理后的 Tensor 来替代完整流水线。

CSV 默认保存在项目 `reports/performance/`，每次单独生成文件。目录可由 `YOLO_REPORT_DIR` 指定；详细字段、统计定义、中断处理与验证步骤见 [性能测试说明](PERFORMANCE_TEST.md)。

接口按现有版本核对：[ONNX Runtime 1.19.2 C++ API](https://github.com/microsoft/onnxruntime/blob/v1.19.2/include/onnxruntime/core/session/onnxruntime_cxx_api.h)、[OpenCV 4.5.1 DNN API](https://github.com/opencv/opencv/blob/4.5.1/modules/dnn/include/opencv2/dnn/dnn.hpp)。OpenCV 用于图像处理和 NMS，模型前向计算由 ONNX Runtime 完成。

## 树莓派编译与运行

使用当前已有的 ARM64 ONNX Runtime SDK、OpenCV 开发包及原工程的 FFmpeg/pigpio 依赖。继续使用根目录 Makefile。

在树莓派项目根目录执行：

```bash
mkdir -p models
cp /home/wuyue/onnx_test/best.onnx models/best.onnx
make -j4 ORT_ROOT=/home/wuyue/opt/onnxruntime-linux-aarch64-1.19.2
sudo ./build/bin/lvgl_YOLO
```

Makefile 已包含 C++17、OpenCV/ORT 头文件与链接参数，ORT 库目录写入运行时搜索路径。编译不用 `sudo`；若旧 build 目录属于 root，先处理该目录的所有权。

默认模型路径 `models/best.onnx` 相对于程序启动时的工作目录。也可直接使用现有模型，不复制文件：

```bash
sudo env YOLO_MODEL_PATH=/home/wuyue/onnx_test/best.onnx ./build/bin/lvgl_YOLO
```

`.onnx` 权重已由原 `.gitignore` 排除，需要在树莓派单独放置。当前要求 FP32 输入 `[1,3,640,640]`，输出 `[1,9,N]`；维度或加载失败会在终端显示具体错误，界面保留冻结帧并允许恢复。

## 上板验收

1. 进入拍照识别页，检查两个按钮、两项时间、五类数量是否完整显示，方向控制和实时预览是否正常。
2. 点击“推理/恢复”，检查冻结帧、推理中提示、最终带框画面，以及右侧数量和本次时间。检测中不能重复提交。
3. 点击恢复，确认检测框清除、实时预览恢复；再次推理，终端不应再次打印模型加载成功日志。
4. 检测过程中返回、重新进入，以及 Ctrl+C 退出，检查是否有崩溃、残留 libcamera-vid 或摄像头被占用。
5. 临时指定不存在的模型路径，确认推理失败时有终端错误，且能够点击恢复。
6. 运行性能测试，观察 10 轮预热、50 轮正式测试及 CSV 保存；完成后只有平均推理耗时更新。核对 CSV 有 10 行 warmup 原始记录、50 行 measurement 原始记录及四项汇总。
7. 测试中返回或 Ctrl+C 退出，检查界面和资源释放，部分 CSV 不应标记为 complete。另测报告目录不可写时的错误提示及恢复操作。

2026-12-27，用户已在树莓派验证上一版本的基础功能与原版 lv_ffmpeg.c。2026-12-28 新增的面板、完整检测计时、10+50 性能测试和 CSV 导出尚待上板验证；PC 没有 Linux/ARM64 编译工具链和运行库。

## 首页图片解码段错误：修复尝试与对照验证

GDB 调用栈为 `page_main → lv_image_set_src → decoder_info → ffmpeg_get_image_header → ffmpeg_open_codec_context`。可以确认崩溃位于首页文件图片的 FFmpeg 解码路径，尚未进入模型加载或推理。

待验证的原因包括：安装 OpenCV 时相关 FFmpeg 开发包和运行库发生变化、编译/链接时混用了不同 FFmpeg 安装，或增量构建复用了旧头文件编译的对象。原 Makefile 只有裸 `-lav*` 链接选项，没有通过 pkg-config 统一选择头文件和库，也没有自动跟踪头文件依赖。另一项可见风险是解码器直接解引用 `streams[index]->codecpar`，未检查流索引、流指针及参数指针。

这些是修复方向，尚不能作为已经确认的根因。FFmpeg 官方对相同主版本的向后 ABI 兼容作出保证，单纯的同主版本安全更新通常不足以解释该问题，见 [FFmpeg API/ABI 兼容规则](https://ffmpeg.org/developer.html#Library-public-interfaces)。

当前保留的构建修复：

- 用 pkg-config 统一 FFmpeg 头文件和链接参数，预先检查开发包是否存在。
- 所有对象依赖 Makefile 和 lv_conf.h，首次应用本修复会自动重编译，避免继续复用旧对象。编译器生成并读取 `.d` 文件，后续包含系统头文件在内的依赖变化会触发重编译。
- 默认保留基本调试行号，并给 lv_ffmpeg.c 保留完整调试信息，便于继续定位。

上一轮修复曾在 lv_ffmpeg.c 中增加版本诊断、参数检查与失败清理。2026-12-27 的对照测试只把该文件恢复到提交 2514946 中的版本，保留修复后的 Makefile，使用独立目录编译：

```bash
make -j4 BUILD_DIR=./build/ffmpeg_original ORT_ROOT=/home/wuyue/opt/onnxruntime-linux-aarch64-1.19.2
sudo ./build/ffmpeg_original/bin/lvgl_YOLO
```

上述功能全部正常，说明在当前环境下不需要这些解码器源码改动。PC 本地已据此恢复原版 lv_ffmpeg.c，仅保留构建修复。此结果尚不能区分究竟是库路径对齐还是旧对象重新编译解决了最初的故障，不能据此断言 LVGL 解码器自身存在缺陷。

正式同步后，在树莓派项目根目录执行：

```bash
make -j4 ORT_ROOT=/home/wuyue/opt/onnxruntime-linux-aarch64-1.19.2
sudo ./build/bin/lvgl_YOLO
```

原版解码器不再打印上一轮添加的 FFmpeg 版本信息。若仍发生段错误，使用 GDB 的 `run` 和 `bt full` 获取带行号和局部变量的调用栈。

补充观察：特定角度下，模型可能对衣服、手套等相似外观物体误检。用户决定暂时保留当前模型与阈值，作为已知局限记录；未对误检率进行量化评估。
