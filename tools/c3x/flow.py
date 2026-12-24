"""TMS320C3x control-flow decoding (killersheaven).

Classifies one 32-bit instruction word by what it does to the program counter.
Bit fields follow MAME's tms320c3x_dasm.cpp (BSD-3-Clause, Aaron Giles), which
switches on op >> 23; the semantics (3 delay slots, condition 0 = unconditional)
follow TI's TMS320C3x User's Guide (SPRU031).
"""
from dataclasses import dataclass
from typing import Optional

COND_NAMES = ["U", "LO", "LS", "HI", "HS", "EQ", "NE", "LT", "LE", "GT", "GE", "",
              "NV", "V", "NUF", "UF", "NLV", "LV", "NLUF", "LUF", "ZUF"] + [""] * 11


@dataclass
class Flow:
    kind: str                 # see KINDS below
    target: Optional[int] = None   # absolute target for direct branches/calls/RPTB end
    reg: Optional[int] = None      # register number for register-indirect branches/calls
    cond: int = 0             # condition code (0 = unconditional)
    delayed: bool = False     # 3 delay slots follow

    @property
    def unconditional(self) -> bool:
        return self.cond == 0


# KINDS:
#   seq      ordinary instruction (falls through)
#   br       branch, direct target          (BR, BRD, Bcond $x, DBcond $x)
#   br_reg   branch to a register           (Bcond Rn, DBcond Rn)
#   call     call, direct target            (CALL $x, CALLcond $x)
#   call_reg call through a register        (CALLcond Rn)
#   trap     TRAPcond n
#   ret      RETScond
#   reti     RETIcond
#   rptb     RPTB: block runs from pc+1 to target (inclusive), then falls through
#   rpts     RPTS: repeats the next instruction
#   swi      software interrupt
#   idle     IDLE / IDLE2 (waits for an interrupt, then falls through)

def decode(op: int, pc: int) -> Flow:
    top = op >> 23
    cond = (op >> 16) & 31
    delayed = bool((op >> 21) & 1)
    if top in (0x0C0, 0x0C1):                       # BR  $abs
        return Flow("br", target=op & 0xFFFFFF)
    if top in (0x0C2, 0x0C3):                       # BRD $abs
        return Flow("br", target=op & 0xFFFFFF, delayed=True)
    if top in (0x0C4, 0x0C5):                       # CALL $abs
        return Flow("call", target=op & 0xFFFFFF)
    if top in (0x0C8, 0x0C9):                       # RPTB $abs
        return Flow("rptb", target=op & 0xFFFFFF)
    if top in (0x0CC, 0x0CD, 0x0CE, 0x0CF):
        return Flow("swi")
    if top == 0x0D0:                                # Bcond(D) Rn
        return Flow("br_reg", reg=op & 31, cond=cond, delayed=delayed)
    if top == 0x0D4:                                # Bcond(D) $rel
        rel = op & 0xFFFF
        rel = rel - 0x10000 if rel & 0x8000 else rel
        return Flow("br", target=(pc + (3 if delayed else 1) + rel) & 0xFFFFFF, cond=cond, delayed=delayed)
    if top in (0x0D8, 0x0D9, 0x0DA, 0x0DB):         # DBcond(D) ARn, Rn
        return Flow("br_reg", reg=op & 31, cond=cond if cond else 32, delayed=delayed)
    if top in (0x0DC, 0x0DD, 0x0DE, 0x0DF):         # DBcond(D) ARn, $rel (always conditional on the AR count)
        rel = op & 0xFFFF
        rel = rel - 0x10000 if rel & 0x8000 else rel
        return Flow("br", target=(pc + (3 if delayed else 1) + rel) & 0xFFFFFF, cond=cond if cond else 32, delayed=delayed)
    if top == 0x0E0:                                # CALLcond Rn
        return Flow("call_reg", reg=op & 31, cond=cond)
    if top == 0x0E4:                                # CALLcond $rel
        rel = op & 0xFFFF
        rel = rel - 0x10000 if rel & 0x8000 else rel
        return Flow("call", target=(pc + 1 + rel) & 0xFFFFFF, cond=cond)
    if top in (0x0E8, 0x0E9, 0x0EA, 0x0EB):
        return Flow("trap", target=op & 31, cond=cond)
    if top == 0x0F0:
        return Flow("reti", cond=cond)
    if top == 0x0F1:
        return Flow("ret", cond=cond)
    if top == 0x027:                                # RPTS
        return Flow("rpts")
    if top == 0x00C:
        return Flow("idle")
    return Flow("seq")


def ends_block(f: Flow) -> bool:
    """True if execution can leave the straight line here (after any delay slots)."""
    return f.kind not in ("seq", "rpts", "idle", "call", "call_reg", "trap", "rptb")


def falls_through(f: Flow) -> bool:
    """True if the next instruction (after delay slots) can also run."""
    if f.kind in ("br", "br_reg", "ret", "reti"):
        return not f.unconditional
    return f.kind != "swi"
