import os
from pathlib import Path

DEFAULT_RD05T_BAM_PARAMS_PATH = (
    Path(__file__).parent / "actuator" / "rd05t_m3_2000.json"
).resolve()
RD05T_BAM_MULTILOAD_REPEAT_PARAMS_PATH = (
    Path(__file__).parent
    / "actuator"
    / "rd05t_m3_2000_multiload_repeat_2026-11-03.json"
).resolve()


def resolve_rd05t_bam_params_path() -> Path:
    override = os.environ.get("MICRODUCK_BAM_PARAMS")
    path = Path(override).expanduser() if override else DEFAULT_RD05T_BAM_PARAMS_PATH
    path = path.resolve()
    if not path.is_file():
        raise FileNotFoundError(f"RD05T BAM parameter file not found: {path}")
    return path


RD05T_BAM_PARAMS_PATH = resolve_rd05t_bam_params_path()
