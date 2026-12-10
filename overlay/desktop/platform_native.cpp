#include "platform_desktop.h"
#include <cstdio>
#include <cstring>
#include <filesystem>
#ifdef _WIN32
#include <windows.h>
#include <dbghelp.h>
namespace {
std::atomic<const char*> *checkpoint = nullptr;
char gCrashLogPath[1024] = "";

void
writeLineBoth(FILE *logFile, const char *line)
{
	std::fputs(line, stderr);
	if(logFile)
		std::fputs(line, logFile);
}

LONG WINAPI crashReport(EXCEPTION_POINTERS *exception) {
	auto process = GetCurrentProcess();
	wchar_t executable[32768]{};
	GetModuleFileNameW(nullptr, executable, 32768);
	auto symbols = std::filesystem::path(executable).parent_path().wstring();
	SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_DEFERRED_LOADS | SYMOPT_FAIL_CRITICAL_ERRORS | SYMOPT_NO_PROMPTS);

	FILE *logFile = gCrashLogPath[0] ? std::fopen(gCrashLogPath, "w") : nullptr;
	const char *cp = checkpoint ? checkpoint->load(std::memory_order_relaxed) : "unknown";
	char header[512];
	std::snprintf(header, sizeof(header), "PCVR crash: exception %08lx, checkpoint %s\n",
	              exception->ExceptionRecord->ExceptionCode, cp ? cp : "unknown");
	writeLineBoth(logFile, header);

	if(SymInitializeW(process, symbols.c_str(), TRUE)) {
		CONTEXT context = *exception->ContextRecord;
		STACKFRAME64 frame{};
		frame.AddrPC.Offset = context.Rip;
		frame.AddrStack.Offset = context.Rsp;
		frame.AddrFrame.Offset = context.Rbp;
		frame.AddrPC.Mode = frame.AddrStack.Mode = frame.AddrFrame.Mode = AddrModeFlat;
		for(int i = 0; i < 32; ++i) {
			alignas(SYMBOL_INFO) char storage[sizeof(SYMBOL_INFO) + 1024]{};
			auto symbol = reinterpret_cast<SYMBOL_INFO*>(storage);
			symbol->SizeOfStruct = sizeof(SYMBOL_INFO);
			symbol->MaxNameLen = 1024;
			DWORD64 displacement = 0;
			IMAGEHLP_LINE64 line{};
			line.SizeOfStruct = sizeof(line);
			DWORD lineDisplacement = 0;
			char row[1536];
			if(SymFromAddr(process, frame.AddrPC.Offset, &displacement, symbol)) {
				if(SymGetLineFromAddr64(process, frame.AddrPC.Offset, &lineDisplacement, &line))
					std::snprintf(row, sizeof(row), "PCVR stack[%02d]: %s (%s:%lu)\n",
					              i, symbol->Name, line.FileName, line.LineNumber);
				else
					std::snprintf(row, sizeof(row), "PCVR stack[%02d]: %s (+0x%llx)\n",
					              i, symbol->Name, (unsigned long long)displacement);
			} else {
				std::snprintf(row, sizeof(row), "PCVR stack[%02d]: 0x%016llx\n",
				              i, (unsigned long long)frame.AddrPC.Offset);
			}
			writeLineBoth(logFile, row);
			if(!StackWalk64(IMAGE_FILE_MACHINE_AMD64, process, GetCurrentThread(), &frame, &context,
			                nullptr, SymFunctionTableAccess64, SymGetModuleBase64, nullptr))
				break;
		}
		SymCleanup(process);
	}
	std::fflush(stderr);
	if(logFile) {
		std::fflush(logFile);
		std::fclose(logFile);
	}
	return EXCEPTION_EXECUTE_HANDLER;
}
}
namespace platform {
void installNativeDiagnostics(std::atomic<const char*> *value, const char *crashDirectory) {
	checkpoint = value;
	if(crashDirectory && crashDirectory[0])
		std::snprintf(gCrashLogPath, sizeof(gCrashLogPath), "%s\\crash.log", crashDirectory);
	SetUnhandledExceptionFilter(crashReport);
}
}
#else
#include <execinfo.h>
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
namespace {
std::atomic<const char*> *checkpoint = nullptr;
char gCrashLogPath[1024] = "";

void
writeCrashHeader(int fd, int sig)
{
	const char prefix[] = "PCVR crash; signal=";
	(void)write(fd, prefix, sizeof(prefix) - 1);
	char numBuf[16];
	int pos = 0;
	int val = sig < 0 ? -sig : sig;
	char rev[16];
	int r = 0;
	do { rev[r++] = char('0' + (val % 10)); val /= 10; } while(val > 0 && r < 12);
	while(r > 0) numBuf[pos++] = rev[--r];
	(void)write(fd, numBuf, pos);
	const char mid[] = " last checkpoint: ";
	(void)write(fd, mid, sizeof(mid) - 1);
	const char *text = checkpoint ? checkpoint->load(std::memory_order_relaxed) : "unknown";
	if(!text) text = "unknown";
	size_t length = 0;
	while(text[length] && length < 128) ++length;
	(void)write(fd, text, length);
	(void)write(fd, "\n", 1);
}

void crash(int sig) {
	void *frames[32];
	const int count = backtrace(frames, 32);
	writeCrashHeader(STDERR_FILENO, sig);
	if(count > 0)
		backtrace_symbols_fd(frames, count, STDERR_FILENO);
	if(gCrashLogPath[0]) {
		const int fd = open(gCrashLogPath, O_WRONLY | O_CREAT | O_TRUNC, 0644);
		if(fd >= 0) {
			writeCrashHeader(fd, sig);
			if(count > 0)
				backtrace_symbols_fd(frames, count, fd);
			close(fd);
		}
	}
	raise(sig);
}
}
namespace platform {
void installNativeDiagnostics(std::atomic<const char*> *value, const char *crashDirectory) {
	checkpoint = value;
	if(crashDirectory && crashDirectory[0])
		std::snprintf(gCrashLogPath, sizeof(gCrashLogPath), "%s/crash.log", crashDirectory);
	struct sigaction action{};
	action.sa_handler = crash;
	action.sa_flags = SA_RESETHAND;
	sigemptyset(&action.sa_mask);
	for(int sig : {SIGSEGV, SIGABRT, SIGILL, SIGFPE, SIGBUS})
		sigaction(sig, &action, nullptr);
}
}
#endif
