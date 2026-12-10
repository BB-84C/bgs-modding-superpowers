# Skyrim 地形预览：细组预算与交接

[预算策略](../godot/skyrim_terrain_lod_budget.gd)是单实例、主线程的记账器：任一时刻最多保留一个四子细组的配额。它不打开文件、不启动线程、不构建或释放资源、不改场景可见性。候选资格由调用方依据既有[距离策略](skyrim-terrain-lod-selector.md)和已验证资产得出；字节费用是**所请求输入文件确切长度之和**，不是显存、内存占用或读吞吐。组父瓦片由调用方始终保留为粗层后备。

## 精确交接

1. 创建策略实例，再调用一次 `configure(max_requests, max_input_bytes, max_fine_slots)`。范围依次是 `0..65536`、`0..1099511627776`、`0..4`，均须整数；小于四槽可以选出候选，但禁止预留完整细组。
2. `choose(candidates)` 输入 `{parent:[x,y,lod], distance, eligible}` 数组，仅对 eligible 排序：先最近距离，其次在完全同距时保留**当前已提交驻留组**，最后按数值 X、Y、LOD。坐标与[距离策略](skyrim-terrain-lod-selector.md#坐标与阈值)相同；子格相对于所属父，不假定全局格相位。非法或重复候选拒绝，不改现有状态。返回 `winner`、`generation`、有序 `ranked` 和 `changed`；无胜者时 `winner=[]`。赢家变化立刻清除旧细层的逻辑选中、使旧代不能提交；旧资源和请求不因赢家变化而提前退款。
3. `reserve_group()` 返回原样 `lease` 和四个有序 `children`。一旦成功即计四槽，从构建、驻留直到已确认回收；不能在未释放的旧组上叠加。`begin_request(child, byte_cost)` 成功才启动实际读取，返回 `request`；两项预算分别是在途票数和输入字节总和。请求与细槽独立，故可以在旧请求仍在途或旧租约退场时读当前赢家的子文件。
4. 主线程在拿到真实读取结果后调用 `finish_request(request, observed_bytes, read_ok)`：恰好一次退还该请求的确切原始收费。只有当前代、读成功、字节数吻合才返回 `adopt:true`；过时代、读取失败和长度不符均不允许构建。此标记是来源准入，**本身不是四槽预留许可**。调用方必须持当前且有效的 `lease`，在同一主线程步骤完成真实非空资源构建，然后 `record_child(lease, request)` 消费本次 build permit。该步骤不是引擎对象验证；没有实际构建就不调用。
5. `commit_group(lease)` 只有四个不同的正确子都已登记才提交。调用方只按 `snapshot().visible_children` 在一次场景更新中显示细子，同时隐藏其父；为空则恢复父。不要用 `winner` 或 `adopt` 控制显示。将要移除旧组时，先 `begin_retire(lease)` 并恢复其父，再真正拆除并等待资源失效；只有实际回收确认后调用 `confirm_released(lease)`。主动退当前组也会使该代变旧；选择变化已推进代次时不重复推进。释放未知、旧、重复或未退场租约明确拒绝，不冲减别组额度。

`lease` 与 `request` 是策略实例产生的字典票据，含实例身份、递增 ID、组代、父等字段。完整原样从派发传到读取完成与回收，**不要重构、去字段或序列化再还原**。这些是调用方持有的进程内对照，不是认证凭据。未知或变形完成拒绝且不退款；同一真实票据坏字节结果正常结算一次但不采用。所有写方法返回 `ok` 和 `reason`；`finish_request` 的 `ok:true` 只表示结算有效，是否可用须看 `adopt`。`snapshot()` 是新的普通字典，含 `winner`, `generation`, `lease`, `slot_state`, `reserved_slots`, `inflight`, `reserved_input_bytes`, `visible_children`；无租约为 `{}`，槽状态为 `idle/building/resident/retiring`，留存或修改返回副本不影响内部。

[源测试](../tests/godot/test_skyrim_terrain_lod_budget.gd)在隔离 Godot 4.7.2 headless 复验精确预算、排序、名义代次、旧/未知/乱序、缺子提交和回收。传入已钉的 LOD32/16 manifest 可读八个真实子文件对的实际字节；此测试不替代场景、绘制、线程或 WeakRef 验收。不实现自动 I/O、游戏距离或世界流送，不保证近景 LAND。
