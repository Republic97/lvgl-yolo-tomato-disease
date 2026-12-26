将树莓派上已验证的 FP32 ONNX 模型放在本目录，文件名为 `best.onnx`。

默认输入 `[1,3,640,640]`，输出 `[1,9,N]`，五类顺序见训练 YAML。

也可用环境变量 `YOLO_MODEL_PATH` 指定模型的绝对路径，具体运行方式见根目录 [接入说明](../INFERENCE_INTEGRATION.md)。权重文件不提交到 Git。
