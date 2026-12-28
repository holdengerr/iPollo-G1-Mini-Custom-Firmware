"""Static audit from campaign-pair-stack-v1 for the direct image."""
import re

# Source-level target sets for the pinned callbacks. At boot allow all five
# full_target_boot_io functions at every dispatch (even type-incompatible).
IO = ("boot_read", "boot_write", "boot_reg_read", "boot_reg_write", "boot_delay")
INDIRECT = {
    "source_core_rail_guard": IO, "rd": IO, "adc_calibrate": IO, "wr.constprop.0": IO,
    "verify_limit.constprop.0": IO, "full_bootstrap_rails_clocks_adc": IO,
    "note": ("trace_event",), "gl_commit": ("launch_linked",), "gl_capture": ("collect",)
}
BRANCH = {"bne", "beq", "blt", "bge", "bltu", "bgeu", "c.beqz", "c.bnez"}
ASSEMBLY = {"_start", "loader_reject", "boot_entry", "boot_park", "boot_trap",
            "boot_trap_fail", "source_async_enter", "async_fault", "async_no_retry",
            "source_stop_control", "d_runtime_endpoint"}


def analyze(work, digest, disasm):
    usage = {}
    for p in work.glob("*.su"):
        for row in p.read_text().splitlines():
            loc, amount, kind = row.split("\t")
            assert kind == "static", row
            name = loc.rsplit(":", 1)[-1]
            usage.setdefault(name, set()).add(int(amount))
    code, starts = {}, {}
    for row in disasm.splitlines():
        fn = re.match(r'^([0-9a-f]+) <([^>]+)>:$',row)
        if fn:
            name = fn[2]
            starts[name] = int(fn[1], 16)
        item = re.match(r'^\s+([0-9a-f]+):\s+([0-9a-f]+)\s+(\S+)(?:\s+(.*))?$', row)
        if item:
            pc = int(item[1],16)
            code[pc] = (name, item[3], item[4] or "", len(item[2]) // 2)
    # The only preamble that sets the stack rather than adjusting it.
    assert code[0x10040][1:3] == ("auipc","sp,0xffff7")
    assert code[0x10044][2].startswith("sp,sp,-640 # 6dc0 ")
    assert code[0x10054][2] == "ra,101d8 <full_boot_main>"
    edges, local = {}, {}
    sites, visited = set(), set()
    for fn, entry in starts.items():
        # Separate entry/park labels do not end a caller. Special handling of
        # boot_entry skips only the verified SP setup and interrupt mask.
        todo = [(entry if fn != "boot_entry" else 0x10048,0)]
        seen = {}
        edges[fn] = set()
        while todo:
            pc, depth = todo.pop()
            if pc in seen:
                assert seen[pc] == depth, (fn,hex(pc),depth,seen[pc])
                continue
            assert depth >= 0 and depth % 16 == 0, (fn,depth)
            seen[pc] = depth
            visited.add(pc)
            label, op, args, size = code[pc]
            parts = args.split(" ")[0].split(",")
            nxt = pc + size
            if op == "c.unimp":
                raise ValueError(hex(pc))
            if op in BRANCH:
                todo.append((int(parts[-1],16),depth))
            elif op in ("jalr","jal","c.jal","c.j","c.jr"):
                if ((op == "jalr" and args in ("zero,0(ra)","zero,0(t0)")) or
                        (op == "c.jr" and args in ("ra","t0"))):
                    assert depth == 0, (fn,pc)
                    if "t0" in args:
                        assert fn.startswith("__")
                    continue
                tail = op == "c.j" or parts[0] == "zero"
                if op in ("jal","c.j","c.jal"):
                    dest = int(parts[-1],16)
                    if tail and label == code[dest][0]:
                        todo.append((dest,depth))
                        continue
                    targets = (code[dest][0],)
                    assert starts[targets[0]] == dest
                elif op == "jalr" and "#" in args:
                    dest = int(args.split("# ")[1].split()[0],16)
                    targets = (code[dest][0],)
                    assert starts[targets[0]] == dest
                    assert code[pc-4][1] == "auipc"
                else:
                    assert op == "jalr" and label in INDIRECT, (label,op,args)
                    targets = INDIRECT[label]
                    sites.add(pc)
                if tail:
                    assert depth == 0, (label,hex(pc),depth)
                for target in targets:
                    edges[fn].add((depth,target))
                if tail:
                    continue
            elif op == "mret":
                assert fn == "boot_trap" and not depth
                continue
            elif parts[0] == "sp":
                assert op == "addi" and parts[1] == "sp", (label,op,args)
                depth -= int(parts[2])
            if "(sp)" in args:
                assert op in ("sb","sh","sw","lw","lbu","lhu")
                off = int(parts[1].split("(")[0])
                width = {"sb":1,"sh":2,"sw":4,"lw":4,"lbu":1,"lhu":2}[op]
                assert 0 <= off <= depth-width, (fn,hex(pc),depth,args)
            todo.append((nxt,depth))
        local[fn] = max(seen.values())
        if fn not in ASSEMBLY and not fn.startswith("__"):
            key = re.sub(r'\.\d+$','',fn)
            key = {"put32":"tq_pack", "be32":"tq_word"}.get(key,key)
            assert usage.get(key) == {local[fn]}, (fn,usage.get(key),local[fn])
    assert len(sites) == 24, len(sites)
    extra = [(hex(pc), v) for pc,v in code.items() if pc not in visited and
             v[1] != "c.unimp" and pc not in (0x1003c,0x10040,0x10044)]
    assert not extra, extra[:5]

    def longest(fn, avoid=None, path=()):
        assert fn not in path, (fn,path)
        choices = [(local[fn],[(fn,local[fn])])]
        for d, callee in sorted(edges[fn]):
            if callee != avoid:
                peak, chain = longest(callee,avoid,path+(fn,))
                choices.append((d+peak,[(fn,d)]+chain))
        return max(choices)

    # Count the 64 bytes left by the non-tail call from full_boot_main into
    # source_async_handoff. That function tail-jumps after dropping its frame.
    assert (64, "source_async_handoff") in edges["full_boot_main"]
    assert (0,"source_async_enter") in edges["source_async_handoff"]
    assert (0,"seam_layout_entry_c") in edges["source_async_enter"]
    assert not edges["async_fault"] and not local["async_fault"]
    assert not edges["source_stop_control"] and not local["source_stop_control"]
    assert not edges["async_no_retry"] and not local["async_no_retry"]
    assert code[starts["source_async_enter"]][1:3] == ("csrrci","zero,mstatus,8")
    assert len([ins for ins in code.values() if ins[1:3] == ("csrrsi","zero,mstatus,8")]) == 1
    assert all(ins[0]=="full_boot_main" for ins in code.values()
               if ins[1:3] == ("csrrsi","zero,mstatus,8"))
    def summary(root,avoid=None):
        peak, chain = longest(root,avoid)
        return {"bytes": peak, "chain": [f"{fn} {size}" for fn,size in chain]}
    pre = summary("full_boot_main","source_async_enter")
    body = summary("source_async_enter")
    all_code = summary("full_boot_main")
    irq = summary("boot_trap")
    assert all_code["bytes"] == max(pre["bytes"],64+body["bytes"])
    stack_bound = max(pre["bytes"]+irq["bytes"],all_code["bytes"])
    assert stack_bound < 0x6dc0-0x5000
    return {
        "sha256": digest, "instructions_visited":len(visited), "callback_sites":len(sites),
        "su_functions_checked":sum(fn not in ASSEMBLY and not fn.startswith("__") for fn in starts),
        "pre_handoff":pre, "interrupt":irq, "foreground":body, "from_boot":all_code,
        "multiply_helper_bytes": local["__muldi3"],
        "stack_partition":0x6dc0-0x5000, "max_with_irq": stack_bound,
        "lowest_sp":hex(0x6dc0-stack_bound), "remaining_to_stack_bottom":0x6dc0-0x5000-stack_bound,
        "conservative_if_one_irq_anywhere":all_code["bytes"]+irq["bytes"],
    }
