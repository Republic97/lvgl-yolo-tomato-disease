# 检测耗时与性能测试

## 两种计时

统一使用 `std::chrono::steady_clock`，单位 ms。

- 单次页面“检测耗时”：YUV 转 BGR、Letterbox、归一化及通道排列、Tensor 构建、Session::Run、输出解析/NMS/计数、画框和标签、缩放到 512×384 以及 RGB565 转换的总耗时。
- 性能页面“平均推理耗时”：正式 50 轮 `Session::Run()` 耗时的算术平均值。

模型加载、取帧与停止预览、任务排队、LVGL 轮询及屏幕刷新、CSV 写入均排除在两种计时之外。单次和性能模式使用同一个完整检测函数，因此 CSV 的端到端耗时与单次检测耗时口径一致。总计时以独立的起止时间计算，原始阶段耗时也一并保留。

## 使用流程

1. 进入检测页，等待摄像头预览正常。也可以先完成一次单次检测，保留检测结果画面。
2. 点击“性能测试”。后台复制当前最后一张完整的 640×480 YUV420P 帧，整个测试重复使用此帧。
3. 同一模型 Session 完成 10 轮完整检测预热，再完成 50 轮完整检测正式测试。每一轮都包含预处理、推理、后处理和结果图像生成。
4. 按钮显示加载/预热/测试/保存进度。检测任务与性能任务串行执行，忙时禁用两个任务按钮与方向按钮。
5. CSV 关闭成功后，LVGL 仅收到平均推理耗时和文件路径，不接收其余统计指标。页面只更新平均值；此前的类别计数和单次检测耗时保留。
6. 测试结束保持冻结画面；点击“推理/恢复”恢复预览。平均值在当前页面内保留；重新进入页面时重置。

## CSV 文件

默认目录是项目启动目录下的 `reports/performance/`，名称为 `performance_UTC日期_UTC时间_进程号_序号.csv`。文件采用独占创建，重复测试不覆盖旧文件；实际绝对路径写到终端。

若要指定目录，例如：

```bash
sudo env YOLO_REPORT_DIR=/home/wuyue/benchmark_results ./build/bin/lvgl_YOLO
```

文件为 UTF-8，十进制小数点固定为 `.`，数值保留六位小数，字段按 CSV 规则引用并转义。整份文件统一为 12 列：

```text
record_type,phase,round,metric,value,unit,preprocess_ms,tensor_ms,inference_ms,postprocess_ms,render_ms,detection_ms
```

通过 `record_type` 区分内容：

| record_type | 含义 |
|---|---|
| metadata | 模型路径、ORT/OpenCV 版本、CPU 与线程设置、尺寸、阈值、请求与完成轮数、计时范围及分位数定义 |
| raw | 逐轮原始数据，phase 为 warmup 或 measurement；round 在各阶段独立从 1 开始 |
| summary | 仅使用 measurement 原始记录计算的四项统计 |
| status | 初始 running，结束时追加 complete、cancelled 或 error；取最后一条状态 |

四项统计：

| metric | 含义 |
|---|---|
| mean_inference_ms | 正式测试平均纯推理耗时 |
| mean_end_to_end_ms | 正式测试平均完整检测耗时 |
| p95_inference_ms | 纯推理 P95，最近秩定义：升序排列后取 ceil(0.95×N) 个样本。N=50 时取第 48 个 |
| p50_inference_ms | 纯推理中位数；N=50 时取第 25、26 个样本的平均值 |

原始耗时列：`preprocess_ms` 包含 YUV 转换和模型输入预处理；`tensor_ms` 为 Tensor 构建及 Run 前准备；`inference_ms` 仅为同步 Run；`postprocess_ms` 为输出解析和 NMS；`render_ms` 包含计数、坐标映射、绘图、缩放和 RGB565 转换；`detection_ms` 为以上整段检测流程。

完整测试包含 10 条 warmup 和 50 条 measurement 原始记录。预热记录保留但不参与任何汇总。中断时仅对已完成的正式轮次给出部分统计，实际轮数写入 metadata，状态为 cancelled/error；这些部分统计不会更新页面平均值。

每轮记录在计时结束后写入并 flush。正常返回页面、Ctrl+C 或 SIGTERM 退出会请求取消 Run 并尽量写入结束状态；强制杀进程或断电时可能只留下 running/不完整文件。分析时应只把最终状态 complete 且正式完成轮数为 50 的文件视为完整测试。

## 上板验证

```bash
make -j4 ORT_ROOT=/home/wuyue/opt/onnxruntime-linux-aarch64-1.19.2
make -j4 test-performance
sudo ./build/bin/lvgl_YOLO
```

`test-performance` 不启动摄像头或模型，验证均值、奇偶样本中位数、P95、CSV 转义、10+50 原始行数、预热排除、唯一文件名和部分结果状态。

还需实机验证新面板、检测/测试/恢复状态切换、模型复用、测试中返回或退出、目录不可写的错误恢复，并重新用 CSV 原始记录计算四项汇总进行核对。PC 本地尚不能执行目标平台编译和这些运行测试。
