# T-15 / CR-06 身份校验根除证据记录

## startedAt 语义决策
选择：统一时间源（start.ts 与 stop.ts 均使用 processStartTime(pid) 读取的进程创建时间；写入登记为 ISO 字符串，停止时 Date.parse 精确比对）。
理由：毫秒级容差窗口会静默放宽安全姿态且制造边界；统一时间源从根消除偏差。代价：旧登记与当前进程创建时间不一致，需 --force-any 才能停止，属可接受安全代价。

## 身份判定规则
- forceAny=true：放行（显式确认，CR-33 保持 --force-stop 与 --force-any 独立语义）。
- 登记时间缺失或不可解析：端点探测为真才放行；否则要求 --force-any。
- 登记时间可解析：必须与观测创建时间精确一致才放行；端点探测为真也不能绕过（陈旧登记+复用端口不误放）。
- 仅读到创建时间而无可比对登记时间：不构成放行证据。

## 安全细节
- Windows 时间读取用 powershell -NoProfile -NonInteractive -Command，pid 仅通过 GDA_PROBE_PID 环境变量传入，命令字符串不含任何运行时输入，杜绝注入面。
- pid 经 Number.isSafeInteger && pid>0 校验后才进入命令；3s 超时；失败返回 null。
- 停止前调用 endpointAlive(port) 真实探测填充缓存，不再使用 stop 路径无填充点的 cachedEndpointAlive。
- --force 仍返回迁移提示（CR-33 不复发）；--force-any 为独立新 flag。
