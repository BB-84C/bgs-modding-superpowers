# xEdit 记录更新批量消息（`bgs-scene-record-updates/v1`）

把 xEdit 读到的**未保存** REFR 变更整批交给正在运行的 worker：CLI 先校验，再用产品唯一的
REFR 数学推导绝对位姿（旋转读数按包 game 选：starfield 用已验收的引擎逆旋转读法，allout4/skyrim-se-classic/skyrim-ng 用导出器的直接 Rz(theta) 读法；两者差一个转置，混用会让「恢复原值」与基线差出一整帧），最后以一次 `state.apply` 原子提交。属于
[T5 控制合同](godot-worker-control-contract.md) 的扩展点，不新增 GDScript wire。

## 消息

```json
{
  "schema": "bgs-scene-record-updates/v1",
  "expected_state_revision": 0,
  "updates": [
    {
      "instance_id": "owned-live-table",
      "record": {"file": "BgsSceneLiveMove.esp", "formId": "0x2000800"},
      "fields": [
        {"path": "DATA\\Position\\X", "bits": "40C80000"},
        {"path": "DATA\\Position\\Y", "bits": "BD0A6281"},
        {"path": "DATA\\Position\\Z", "bits": "BBEEC000"},
        {"path": "DATA\\Rotation\\X", "bits": "00000000"},
        {"path": "DATA\\Rotation\\Y", "bits": "80000000"},
        {"path": "DATA\\Rotation\\Z", "bits": "4096CBE4"},
        {"path": "XSCL", "bits": "3F7AE147"}
      ]
    }
  ]
}
```

规则：

- 根键恰为 `schema / expected_state_revision / updates`；`updates` 为 1..256 项，同一批内
  `instance_id` 不得重复。
- `instance_id` 必须是该 worker 实际加载的成员之一（`start` 时从 ready 记录，写进
  `control.json.instances`）；不在其中即整批拒绝。
- `record.file` + `record.formId` 只是审计绑定（`0x` 前缀可省，输出统一 8 位大写），
  **不从记录身份推导几何**。
- `fields` 恰为 7 个 REFR 叶，顺序固定：`DATA\Position\X|Y|Z`、
  `DATA\Rotation\X|Y|Z`、`XSCL`；每项只有 `path` 与 `bits`。`bits` 取 xEdit
  `valueDetails.bitsHex` 的 8 位十六进制（同一 4 字节的显示字面），NaN/Inf 拒绝。
- 位姿由 [`starfield_ref_math.placement_matrix(position, rotation_radians, scale)`](../scripts/starfield_ref_math.py)
  推导——与已验收 REFR 数学同一实现；调用方**不提交矩阵**，避免第二套数学。
- `expected_state_revision` 必须等于 worker 当前 revision；不相等由 CLI 拒绝并打印当前值
  （先读状态再建批，不猜、不重放旧批）。
- 一批 = 一次 `state.apply`：整批全部合法才提交，相机不变；成功 `state_revision + 1`，
  随后用 `capture` 取帧。拒绝不改 revision，但消耗一个 sequence。

## CLI

```text
python -B tools/bgs-scene/scripts/bgs_scene_worker.py apply-records \
  --work-root <ABS_OWNED_ROOT> --session-id <SESSION> --batch <ABS_BATCH_JSON> [--timeout 120]
```

成功打印 `{ok, status:"applied", sequence, state_revision, batch:<pin>, updates:[{instance_id,
record, placement}]}`；批本身非法 exit 2，worker 拒绝 exit 3，超时 exit 4。批的 pin 与
采纳 revision 记入 `control.json.last_records`。

## 录制 fixture（2026-11-20 已验收 mixed22，X 5→6.25）

| 叶 | 基线 bits | 改为 |
|---|---|---|
| `DATA\Position\X` | `40A00000` | `40C80000` |
| `DATA\Position\Y` | `BD0A6281` | 不变 |
| `DATA\Position\Z` | `BBEEC000` | 不变 |
| `DATA\Rotation\X` | `00000000` | 不变 |
| `DATA\Rotation\Y` | `80000000` | 不变 |
| `DATA\Rotation\Z` | `4096CBE4` | 不变 |
| `XSCL` | `3F7AE147` | 不变 |

该组 bits 推导出的矩阵与当时采纳的 `placement_matrix_row_major` 逐项相同；只换 X 时矩阵
只有索引 3 变化（5→6.25），其余分量不变。测试常量见
[`tests/godot/test_worker_cli.py`](../tests/godot/test_worker_cli.py) 的 `RecordBatchTests`。
