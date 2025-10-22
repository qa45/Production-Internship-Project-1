# 步骤 1：模式进入与初始化
- 新增 app/my_project_mode.c 和 app/my_project_mode.h 用于承载项目模式逻辑。
- my_project_mode_ctx_t 结构体记录首次进入标记、采样定时器、传感器选择以及缓存的遥测数据。
- MyProjectMode_Process() 通过 MyProjectMode_FirstEnter() 执行惰性初始化，并输出 "[Project Mode] init..."。
- app.c 只在 Project Mode 分支中调用 MyProjectMode_Process()，其他模式保持原状。

---

# 步骤 2：周期采样与缓冲
- 默认每 3 秒采样一次；采样间隔和采样次数参数仍可调节。
- 使用 100 个槽位的环形缓冲区保留最新的原始读数。
- 通过 UART 控制台输出 "[Project] sample ..." 日志以便追踪。

---

# 步骤 3：数据处理（截尾平均）
- MyProjectMode_HasEnoughSamples() 用于确认每一批采样是否完成。
- MyProjectMode_GetRecentSamples() 从环形缓冲区提取最近的 N 个数据。
- 在求平均之前去除最大值和最小值，并将结果写入 last_average_raw、last_min_raw、last_max_raw。
- 记录 "[Project] processed avg ..." 后清空缓冲区，为下一轮循环做好准备。

---

# 步骤 4：阈值检测与 LED 告警
- 将光照、气压、温度、湿度分别映射到 D6/D7/D8/D11，并允许阈值配置。
- MyProjectMode_UpdateAlarmIndicator() 会重置 LED、对比平均值与阈值，并更新 alarm_active。
- 处理阶段直接触发告警更新，形成“采样→平均→告警”的闭环。

---

# 步骤 5：上行帧封装（DevEui 占位）
- MyProjectMode_SendAverage() 将平均值编码为 9 字节帧：AA + DevEui[6] + DevEui[7] + type + counter + integer_hi + integer_lo + decimal + 0F。
- 为诊断缓存最后一次帧、发送状态和时间戳。
- MyProjectMode_HandleDownlinkList() 将下行列表排空到 last_down_payload，并释放堆节点。
- MyProjectMode_InitDevEui() 仍采用占位字节；后续需替换为真实的 DevEui（高字节在前）。

---

# 步骤 6：遥测显示
- MyProjectMode_InitDisplay() 与 MyProjectMode_UpdateDisplay() 驱动 240×320 LCD，首次使用时完成清屏和标题绘制。
- 状态页展示 DevEui、传感器信息、采样进度、平均统计、告警状态、最后一帧、发送结果及下行概览。
- 新增“点击底部打开菜单”提示，帮助用户发现配置入口。
- display_dirty 在采样、处理或下行更新后协调重绘。

---

# 步骤 7：触控菜单与参数控制
- 新增 menu.c 和 menu.h 模块集中处理菜单绘制与触控。
- 主界面底部保留红色“Menu”按钮进入参数子页面，在子页面内可调节采样间隔（1000–60000 ms）、采样次数（3–100）和传感器类型。
- ProjectMenu_Draw() 绘制加减按钮以及保存/取消控件；选项在确认前保留于暂存配置中。
- MyProjectMode_HandleTouchInput() 贯通全局 Pen_Point 触控坐标，派发事件，并通过 MyProjectMode_ApplyMenuConfig() 应用确认后的设置。
- 应用新配置会重置采样状态、刷新遥测页面并干净地关闭菜单。

# 步骤 8：Flash 快照持久化
- 新增 app/project_flash_store.c + app/project_flash_store.h，封装双页循环写入、序号与 CRC 校验，提供 Init/Load/Save 接口。
- MyProjectMode_FirstEnter() 启动时初始化快照模块，若检测到有效记录则恢复 DevEui、上报计数、传感器类型/值及最后下行数据。
- 主界面底部增设红/绿/蓝三色按钮：Menu（进入配置）、Stop/Start（控制采样启停）、Save（在停止状态下写入 Flash）。保存成功后记录序号、刷新状态提示。
- 加入 flash_snapshot_dirty/saved 标记，采样处理或下行更新时置脏，界面显示 “Flash: Pending / Saved seq N”，并在主界面展示最近快照的 DevEui、Count、Sensor 值、小数部分及下行数据（无快照时显示“-”占位）。

## 备注
- 若需保留更长的下行载荷，可增大 MY_PROJ_DOWNLINK_CACHE_SIZE。
- 建议持续开启帧、下行、发送结果的 UART 日志，方便联合调试。
- 记得在 Keil 工程中手动添加 app/menu.c 与 app/menu.h（本仓库未改动工程文件）。
- Flash 快照计划：预留两页（各 2 KB）循环写入包含 DevEui、上报计数、传感器类型与数值（含小数）、最后下行数据、递增序号与 CRC 的记录；新增 app/project_flash_store.c/.h 模块提供 Init/Load/Save 接口；父页底部左/右触控分别打开菜单与手动保存，保存成功后在状态区域显示 "Flash: Snapshot saved"，如有未保存修改则提示 "Flash: Not saved"。
- 同步将 app/project_flash_store.c 与 app/project_flash_store.h 加入 Keil 工程编译列表。
