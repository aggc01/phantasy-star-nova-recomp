"""insn.py: Capstone's decode as light objects, for analyze.py, which looks at millions of single instructions.

Capstone's own Python objects copy each instruction with all its details, about 2 KB, and make every operand a ctypes
structure: the decode took nearly all of the analysis' time, and so much memory traffic that any other work on the PC slowed
it by half. Here the same C call's answer is read straight from its memory, only the fields named below, and equal operands
are one object. The names are Capstone's (an instruction's id, address, size, cc, mnemonic, op_str and operands; an operand's
type, reg, imm, mem and shift)."""
import ctypes
import struct

import capstone
from capstone.arm import ARM_OP_MEM, ArmOp, ArmOpMem, ArmOpShift, ArmOpValue, CsArm

string_at = ctypes.string_at


def layout(size, *fields):
    """a Struct that reads the fields, given as (offset, format), of a C structure of this size"""
    form, at = "<", 0
    for offset, f in fields:
        form += f"{offset - at}x{f}"
        at = offset + struct.calcsize("<" + f)
    return struct.Struct(form + f"{size - at}x")


Raw, Detail = capstone._cs_insn, capstone._cs_detail
INSN = layout(ctypes.sizeof(Raw), (Raw.id.offset, "I"), (Raw.size.offset, "H"), (Raw.mnemonic.offset, "32s"), (Raw.op_str.offset, "160s"), (Raw.detail.offset, "Q"))
ARCH = Detail.arch.offset + CsArm.cc.offset                      # what is read of the details starts here ...
OPS = CsArm.operands.offset - CsArm.cc.offset                    # ... the operands this much further on
OP_SIZE, FEW = ctypes.sizeof(ArmOp), 4                           # (nearly every instruction has at most 4 operands)
HEAD = layout(OPS, (0, "I"), (CsArm.op_count.offset - CsArm.cc.offset, "B"))
VALUE, MEM = ArmOp.value.offset, ArmOp.value.offset + ArmOpValue.mem.offset
OP = layout(OP_SIZE, (ArmOp.shift.offset + ArmOpShift.type.offset, "I"), (ArmOp.shift.offset + ArmOpShift.value.offset, "I"), (ArmOp.type.offset, "I"),
            (MEM + ArmOpMem.base.offset, "I"), (MEM + ArmOpMem.index.offset, "I"), (MEM + ArmOpMem.scale.offset, "i"), (MEM + ArmOpMem.disp.offset, "i"))
IMM = struct.Struct("<i")
NAMES = capstone.Cs(capstone.CS_ARCH_ARM, capstone.CS_MODE_THUMB)
assert ctypes.sizeof(ctypes.c_void_p) == 8


class Shift:
    __slots__ = ("type", "value")


class Mem:
    __slots__ = ("base", "index", "scale", "disp")


class Operand:
    """one operand. Shared by every instruction that has the same one: not to be changed"""
    __slots__ = ("type", "reg", "imm", "mem", "shift")

    def __init__(self, raw):
        self.shift = Shift()
        self.shift.type, self.shift.value, self.type, self.reg, index, scale, disp = OP.unpack(raw)
        self.imm = IMM.unpack_from(raw, VALUE)[0]
        self.mem = None
        if self.type == ARM_OP_MEM:
            self.mem = Mem()
            self.mem.base, self.mem.index, self.mem.scale, self.mem.disp = self.reg, index, scale, disp


class Insn:
    __slots__ = ("id", "address", "size", "cc", "mnemonic", "text", "operands")

    @property
    def op_str(self):
        return self.text.partition(b"\0")[0].decode("ascii")

    @staticmethod
    def reg_name(register):
        return NAMES.reg_name(register)


class Decoder:
    """single instructions of one mode"""

    def __init__(self, mode):
        self.cs = capstone.Cs(capstone.CS_ARCH_ARM, mode)
        self.cs.detail = True
        lib = capstone._cs
        self.disasm, self.free = lib["cs_disasm"], lib["cs_free"]     # (the library's functions once more, with plain addresses for arguments)
        self.disasm.restype = ctypes.c_size_t
        self.disasm.argtypes = [ctypes.c_size_t, ctypes.c_char_p, ctypes.c_size_t, ctypes.c_uint64, ctypes.c_size_t, ctypes.c_void_p]
        self.free.restype, self.free.argtypes = None, [ctypes.c_void_p, ctypes.c_size_t]
        self.handle = self.cs.csh if isinstance(self.cs.csh, int) else self.cs.csh.value
        self.out = ctypes.c_void_p()
        self.at = ctypes.addressof(self.out)
        self.names, self.seen = {}, {}      # {raw mnemonic: its text}, {raw operand: its object}

    def one(self, code, address):
        """the instruction at the start of `code`, or None"""
        if not self.disasm(self.handle, code, len(code), address, 1, self.at):
            return None
        where = self.out.value
        i = Insn()
        i.address = address
        i.id, i.size, name, i.text, detail = INSN.unpack(string_at(where, INSN.size))
        d = string_at(detail + ARCH, OPS + FEW * OP_SIZE)
        i.cc, count = HEAD.unpack_from(d)
        if count > FEW:
            d = string_at(detail + ARCH, OPS + count * OP_SIZE)
        self.free(where, 1)
        i.mnemonic = self.names.get(name)
        if i.mnemonic is None:
            i.mnemonic = self.names[name] = name.partition(b"\0")[0].decode("ascii")
        ops = []
        for at in range(OPS, OPS + count * OP_SIZE, OP_SIZE):
            raw = d[at:at + OP_SIZE]
            op = self.seen.get(raw)
            if op is None:
                op = self.seen[raw] = Operand(raw)
            ops.append(op)
        i.operands = ops
        return i
