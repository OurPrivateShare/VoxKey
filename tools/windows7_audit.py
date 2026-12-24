"""Report screened Windows 7 loader blockers; not an offline OS export database."""
from pathlib import PurePosixPath

# Each entry is a documented post-Win7 API. This is a regression screen,
# not a complete mapping of Windows APIs. It also looks through package-local
# forwarded exports; GetProcAddress calls still need runtime branch testing.
WATCH={
    "SetThreadInformation":"Windows 8","GetThreadInformation":"Windows 8",
    "GetSystemTimePreciseAsFileTime":"Windows 8","GetCurrentThreadStackLimits":"Windows 8",
    "WaitOnAddress":"Windows 8","WakeByAddressAll":"Windows 8","WakeByAddressSingle":"Windows 8",
    "GetProcessInformation":"Windows 8","SetProcessInformation":"Windows 8",
    "GetProcessMitigationPolicy":"Windows 8","SetProcessMitigationPolicy":"Windows 8",
    "CreateFile2":"Windows 8","GetSystemCpuSetInformation":"Windows 10",
    "GetThreadDescription":"Windows 10 1607","SetThreadDescription":"Windows 10 1607",
    "GetDpiForWindow":"Windows 10 1607","SetProcessDpiAwarenessContext":"Windows 10 1703",
    "CreateDXGIFactory2":"Windows 8.1","RoGetActivationFactory":"Windows 8",
    "WindowsCreateStringReference":"Windows 8","WindowsGetStringRawBuffer":"Windows 8",
}
PATCH={"SetDefaultDllDirectories":"KB2533623 on Windows 7",
       "AddDllDirectory":"KB2533623 on Windows 7","RemoveDllDirectory":"KB2533623 on Windows 7"}
def audit(records):
    byname={PurePosixPath(k).name.lower():(k,v) for k,v in records.items()}
    required=set();late=set();patch=set();contracts=set();rt=set()
    def follow(dep,symbol):
        chain=[];seen=set()
        while dep in byname and (dep,symbol) not in seen:
            seen.add((dep,symbol));target=byname[dep][1].get("forwarders",{}).get(symbol)
            if not target or "." not in target:break
            chain.append(dep+"!"+symbol);dep,symbol=target.rsplit(".",1);dep=dep.lower()
            if not dep.endswith(".dll"):dep+=".dll"
        return dep,symbol,chain
    for file,pe in records.items():
        for kind in ("normal_imports","delay_imports"):
            for dep,symbols in pe.get(kind,{}).items():
                if dep.startswith("api-ms-win-crt-"):rt.add(dep)
                if dep.startswith("api-ms-") and dep not in byname:contracts.add(dep)
                for symbol in symbols:
                    dll,fn,chain=follow(dep,symbol)
                    entry=(file,dll,fn," -> ".join(chain))
                    if "winrt-" in dll or fn in WATCH:
                        (required if kind=="normal_imports" else late).add(entry)
                    if fn in PATCH:patch.add(entry)
    def serialize(entries):return [{"consumer":f,"module":dll,"function":fn,"via_forwarders":c,
                        "minimum_or_patch":WATCH.get(fn,PATCH.get(fn,"Windows 8 or newer WinRT contract"))}
                        for f,dll,fn,c in sorted(entries)]
    return {"assessment":"screened known static imports only; no Windows 7/8.1 execution or full OS export comparison",
        "pe_count":len(records),"architecture":sorted({v["machine"] for v in records.values()}),
        "known_blocking_static":serialize(required),"newer_delay_imports_requiring_runtime_guards":serialize(late),
        "imports_requiring_downlevel_updates":serialize(patch),"external_apiset_contracts":sorted(contracts),
        "ucrt_api_sets_referenced":sorted(rt),"watch_list_symbols":sorted(WATCH),
        "windows_sources":["https://learn.microsoft.com/windows/win32/api/processthreadsapi/nf-processthreadsapi-setthreadinformation",
            "https://learn.microsoft.com/windows/win32/api/roapi/nf-roapi-rogetactivationfactory",
            "https://learn.microsoft.com/windows/win32/api/winstring/nf-winstring-windowscreatestringreference",
            "https://learn.microsoft.com/cpp/windows/universal-crt-deployment"]}


if __name__=="__main__":
    import argparse,json
    from pathlib import Path
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("pe_imports",type=Path)
    p.add_argument("--output",type=Path)
    opts=p.parse_args()
    records=json.loads(opts.pe_imports.read_text(encoding="utf-8"))
    if not records or any("normal_imports" not in pe for pe in records.values()):
        raise SystemExit("Rebuild the detailed import report with tools/pe_audit.py first")
    result=audit(records)
    out=json.dumps(result,indent=2,ensure_ascii=False)
    if opts.output:opts.output.write_text(out,encoding="utf-8")
    else:print(out)
    raise SystemExit(1 if result["known_blocking_static"] else 0)
