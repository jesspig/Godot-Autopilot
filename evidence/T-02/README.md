# T-02 证据目录

- 任务：CR-02 实例寻址与端口模型彻底根除（D-01 选项 A：删除 HTTP 传输与端口模型，IPC 唯一寻址）。
- 字段口径：AC-02「登记文件无 port 字段」按顶层 `port` / `port_source` 删除解释；`endpoints.ipc.port` 为 Windows TCP 环回 IPC 端点坐标，不是虚构控制端口；`gda status` / `gda list` 的诊断字段保留并在本目录记录口径。
