// On an unhandled exception (access violation etc.), print a symbolized stack
// trace to stderr and to openscope-crash.txt next to the exe, then let
// Windows terminate the process. Needs the PDB beside the exe for names.
#include "CrashHandler.h"

#ifdef _WIN32
#include <windows.h>
#include <dbghelp.h>

#include <cstdio>
#include <cstring>

namespace {

void writeTrace(FILE* out, EXCEPTION_POINTERS* ep) {
    HANDLE proc = GetCurrentProcess();
    HANDLE thread = GetCurrentThread();
    SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
    SymInitialize(proc, nullptr, TRUE);
    CONTEXT ctx = *ep->ContextRecord;
    STACKFRAME64 frame{};
    frame.AddrPC.Offset = ctx.Rip;
    frame.AddrPC.Mode = AddrModeFlat;
    frame.AddrFrame.Offset = ctx.Rbp;
    frame.AddrFrame.Mode = AddrModeFlat;
    frame.AddrStack.Offset = ctx.Rsp;
    frame.AddrStack.Mode = AddrModeFlat;
    std::fprintf(out, "openscope-qt crashed: exception 0x%08lx at %p\n", ep->ExceptionRecord->ExceptionCode, ep->ExceptionRecord->ExceptionAddress);
    for (int i = 0; i < 48; ++i) {
        if (!StackWalk64(IMAGE_FILE_MACHINE_AMD64, proc, thread, &frame, &ctx, nullptr, SymFunctionTableAccess64, SymGetModuleBase64, nullptr) || !frame.AddrPC.Offset)
            break;
        char buf[sizeof(SYMBOL_INFO) + 512];
        auto* sym = reinterpret_cast<SYMBOL_INFO*>(buf);
        sym->SizeOfStruct = sizeof(SYMBOL_INFO);
        sym->MaxNameLen = 511;
        DWORD64 disp = 0;
        IMAGEHLP_LINE64 line{};
        line.SizeOfStruct = sizeof(line);
        DWORD ldisp = 0;
        char mod[MAX_PATH] = "?";
        HMODULE hm = nullptr;
        if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCSTR>(frame.AddrPC.Offset), &hm))
            GetModuleFileNameA(hm, mod, MAX_PATH);
        const char* base = std::strrchr(mod, '\\') ? std::strrchr(mod, '\\') + 1 : mod;
        if (SymFromAddr(proc, frame.AddrPC.Offset, &disp, sym)) {
            if (SymGetLineFromAddr64(proc, frame.AddrPC.Offset, &ldisp, &line))
                std::fprintf(out, "  #%02d %s!%s  %s:%lu\n", i, base, sym->Name, line.FileName, line.LineNumber);
            else
                std::fprintf(out, "  #%02d %s!%s+0x%llx\n", i, base, sym->Name, disp);
        } else {
            std::fprintf(out, "  #%02d %s+0x%llx\n", i, base, frame.AddrPC.Offset - reinterpret_cast<DWORD64>(hm));
        }
    }
    std::fflush(out);
}

LONG WINAPI onCrash(EXCEPTION_POINTERS* ep) {
    writeTrace(stderr, ep);
    char path[MAX_PATH];
    if (GetModuleFileNameA(nullptr, path, MAX_PATH)) {
        if (char* slash = std::strrchr(path, '\\')) {
            FILE* f = nullptr;
            if (strcpy_s(slash + 1, size_t(path + MAX_PATH - (slash + 1)), "openscope-crash.txt") == 0 && fopen_s(&f, path, "w") == 0 && f) {
                writeTrace(f, ep);
                std::fclose(f);
            }
        }
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

}  // namespace

void installCrashHandler() { SetUnhandledExceptionFilter(onCrash); }
#else
void installCrashHandler() {}
#endif
