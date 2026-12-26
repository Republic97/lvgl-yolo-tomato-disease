# 阶段三：LVGL 单次推理接入说明

## 本轮功能

- “推理/恢复”按钮上移，下方增加“性能测试”按钮。
- 右侧分别显示五类数量、本次推理时间、平均推理时间。
- “性能测试”暂时禁用，平均推理时间显示 `-- ms`。本轮不执行预热、多轮计时、线程数比较或性能报告写入；待测试指标确定后接入。
- 点击“推理/恢复”：停止采集，检测最后一个完整采集帧，显示带框图像、各类数量和本次推理时间。再次点击恢复实时预览，清空本次结果。
- 检测期间暂时禁用推理和方向按钮；返回按钮仍可使用。返回或 Ctrl+C 退出时，先请求取消推理、等待线程退出，再释放摄像头和图像资源。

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
- 界面的“推理时间”仅为 `std::chrono::steady_clock` 记录的一次同步 `session.Run()` 耗时，不包括模型加载、预处理、NMS、绘图和界面刷新。首次运行可能包含运行时的首次执行开销，不能当作预热后的平均值。

接口按现有版本核对：[ONNX Runtime 1.19.2 C++ API](https://github.com/microsoft/onnxruntime/blob/v1.19.2/include/onnxruntime/core/session/onnxruntime_cxx_api.h)、[OpenCV 4.5.1 DNN API](https://github.com/opencv/opencv/blob/4.5.1/modules/dnn/include/opencv2/dnn/dnn.hpp)。OpenCV 用于图像处理和 NMS，模型前向计算由 ONNX Runtime 完成。

## 树莓派编译与运行

使用当前已有的 ARM64 ONNX Runtime SDK、OpenCV 开发包及原工程的 FFmpeg/pigpio 依赖。继续使用根目录 Makefile。

在树莓派项目根目录执行：

```bash
mkdir -p models
cp /home/wuyue/onnx_test/best.onnx models/best.onnx
make -j2 ORT_ROOT=/home/wuyue/opt/onnxruntime-linux-aarch64-1.19.2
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
6. “性能测试”保持禁用，平均时间仍为 `-- ms`。

本地 PC 未配置 Linux/ARM64 编译工具链和运行库，尚未完成目标平台编译与摄像头、触摸屏实测；以上项目需在树莓派验证。
