"""Resolve a load-order FormID using the daemon's files.list slot tokens."""
import re


def file_slots(files):
    slots = {}
    for row in files:
        slot = re.sub(r"[\s:]", "", str(row.get("loadOrderFileId", ""))).upper()
        if re.fullmatch(r"[0-9A-F]{2}|FE[0-9A-F]{3}|FD[0-9A-F]{2}", slot) and row.get("fileName"):
            slots[slot] = row["fileName"]
    return slots


def owner_slot(form_id, slots, game=None):
    """FE has 12 slot bits, FD has 8 in Starfield but can be a full slot elsewhere."""
    value = str(form_id).strip().upper().removeprefix("0X")
    if not re.fullmatch(r"[0-9A-F]{1,8}", value):
        return None
    value = value.zfill(8)
    if value.startswith("FE"):
        return value[:5]
    if value.startswith("FD") and (game == "starfield" or any(len(k) == 4 and k.startswith("FD") for k in slots)):
        return value[:4]
    return value[:2]
