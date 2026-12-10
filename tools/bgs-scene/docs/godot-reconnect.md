# xEdit 会话重连（T6）

常驻 Godot worker 不重启地跨过 xEdit 会话的关闭与重开。**worker 本身不连接 xEdit**：检测与
重读由调用方侧控制面完成（读回 xEdit 当前记录 → 生成一次会话观察 → 状态机决定是否刷新 →
用既有 `state.apply` 把新位姿交给同一个 worker）。worker 只看到一次合法的状态更新。

合同入口：[T5 控制合同](godot-worker-control-contract.md)；记录更新批：[记录更新批量消息](godot-record-updates.md)。

## 会话观察（`bgs-scene-xedit-session/v1`）

```json
{
  "schema": "bgs-scene-xedit-session/v1",
  "observed_at_ms": 1766000000000,
  "session": {
    "pid": 94432,
    "created_time": "133400000000000000",
    "contract": "0.26",
    "profile": "BgsSceneNativeAuthoring",
    "plugins_sha256": "<64 lower hex of the loaded order>",
    "dirty": true,
    "pending": 0
  },
  "records": [
    {"instance_id": "owned-live-table",
     "record": {"file": "BgsSceneLiveMove.esp", "formId": "0x02000800"},
     "fields": [{"path": "DATA\\Position\\X", "bits": "40C80000"}, "… 共 7 个 REFR 叶"]}
  ]
}
```

- 由调用方在每次读回后生成；`records` 形状与[记录更新批量消息](godot-record-updates.md)的
  `updates` 完全相同（7 个 REFR 叶、实例绑定），因此观察可以直接变成一次批。
- 会话身份 = `pid` + `created_time`（Windows FILETIME）。只看 PID 不够：PID 会被复用。
- `contract/profile/plugins_sha256` 是**兼容性判据**：worker 的场景包是在旧载入顺序下导出的，
  三者任一变化都说明实例绑定/成员可能不再成立。
- `observed_at_ms` 单调时钟：小于等于上次观察的观察一律忽略（重放/乱序保护）。
- `dirty/pending` 只随观察记录，不参与准入（xEdit 未保存状态正是本工具的输入）。

## 状态机

状态存 `session/reconnect.json`（`bgs-scene-reconnect-state/v1`）：`generation`、`binding`
（五项身份）、`last_records_sha256`、`last_observed_at_ms`、`last_decision`、`last_applied`。

| 事件 | 条件 | 动作 | generation |
|---|---|---|---|
| `attach` | 还没有 binding | 应用本观察的批 | +1 |
| `refresh` | 同会话（pid+created 相同），记录摘要变了 | 应用本观察的批 | 不变 |
| `reconnect` | 会话身份变了（旧会话关闭/新会话打开），三项兼容 | 应用本观察的批，替换 binding | +1 |
| `noop` | 同会话且记录摘要未变 | 不提交 | 不变 |
| `stale` | 观察时钟不新于上次 | 不提交，时钟不回退 | 不变 |
| `reject` | 新会话的 contract/profile/plugins_sha256 与 binding 不同 | 不提交、保留旧 binding | 不变 |

`reject` 的语义是**不要混数据**：worker 仍显示旧载入顺序下的场景，正确处置是用从新载入顺序
导出的场景包重启 worker，而不是把新会话的位姿塞进旧场景。

应用顺序：`records_digest`（实例排序、formId 归一化、bits 大写）→ `decide` → 校验批
（实例必须在 ready 成员内、`expected_state_revision` 必须等于 worker 当前 revision）→
一次 `state.apply` → 把 `sequence/state_revision/records_sha256/op/generation` 写入
`control.json.last_records` 与 `reconnect.json.last_applied`。

## CLI

```text
python -B tools/bgs-scene/scripts/bgs_scene_worker.py reconnect \
  --work-root <root> --session-id <session> --observation <observation.json> [--dry-run] [--timeout 120]
```

输出 `{ok, op, reason, generation, session{pid,created_time,profile,contract,dirty,pending},
records_sha256, state_revision, [sequence, updates], reconnect_state}`。
`--dry-run` 只做决定、不提交也不落盘（现场预检用）。退出码：观察/批形状非法 2，
worker 拒绝该批 3，`reject`（需重启 worker）5，超时 4。

## 信任边界与 fixture

- 观察来自调用方对 xEdit 的读回，不是 worker 自己认证的来源；`record` 身份只是审计绑定。
- 单测 fixture 是"两个会话"的**组合值**：REFR 叶取 2026-11-20 已验收 mixed22 读回
  （X=5 与 X=6.25），session 身份值是 fixture 常量，**不是**一次真实会话记录。
  现场重连用真实两次 xEdit 会话的 `pid/created_time` 与当次读回。
