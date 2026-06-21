#!/usr/bin/env python3
"""Regression check for the WakeNet sensitivity selected by the firmware."""

from pathlib import Path


source = Path("src/app_xiaozhi_wake.c").read_text()
expected = "wn->create(model_name, DET_MODE_95)"
threshold = "wn->set_det_threshold(wn_data, 0.50f, 1)"

if expected not in source:
    raise SystemExit(
        "WakeNet must use DET_MODE_95 so the single ICS-43434 microphone "
        "can reliably detect '你好小智'."
    )

if threshold not in source:
    raise SystemExit(
        "WakeNet must lower the single-microphone threshold to 0.50 after "
        "selecting DET_MODE_95."
    )
