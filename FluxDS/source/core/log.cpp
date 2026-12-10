#include "log.h"
#include <3ds.h>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <sys/stat.h>

#include <deque>
#include <mutex>
#include <string>
#include <vector>

static const char *LOG_DIR = "sdmc:/3ds/FluxDS";
static const char *LOG_FILE = "sdmc:/3ds/FluxDS/fluxds.log";
static const long MAX_LOG_BYTES = 512 * 1024;
static std::deque<std::string> logBuffer;
static const size_t MAX_LOG_LINES = 22;
static std::mutex logMutex;
static bool fileLoggingEnabled = true;
static FILE *logFile = nullptr;

static void closeLogFile() {
	if (logFile) {
		fflush(logFile);
		fclose(logFile);
		logFile = nullptr;
	}
}

static void openLogFile() {
	closeLogFile();
	mkdir("sdmc:/3ds", 0700);
	mkdir(LOG_DIR, 0700);
	logFile = fopen(LOG_FILE, "w");
	if (logFile) {
		setvbuf(logFile, nullptr, _IOLBF, 4096);
		fputs("=== FluxDS log ===\n", logFile);
		fflush(logFile);
	}
}

static void fmtPut(char *&o, char *end, char c) {
	if (o < end) {
		*o++ = c;
	}
}

static void fmtNum(char *&o, char *end, unsigned long long v, int base, bool neg, int width, char pad, bool upper) {
	char tmp[24];
	const char *dig = upper ? "0123456789ABCDEF" : "0123456789abcdef";
	int n = 0;
	do {
		tmp[n++] = dig[v % (unsigned)base];
		v /= (unsigned)base;
	} while (v && n < 24);
	int need = n + (neg ? 1 : 0);
	while (width > need) {
		fmtPut(o, end, pad);
		width--;
	}
	if (neg) {
		fmtPut(o, end, '-');
	}
	while (n--) {
		fmtPut(o, end, tmp[n]);
	}
}

static int fmtInt(char *out, int cap, const char *fmt, va_list ap) {
	char *o = out;
	char *end = out + (cap > 0 ? cap - 1 : 0);
	while (*fmt) {
		if (*fmt != '%') {
			fmtPut(o, end, *fmt++);
			continue;
		}
		fmt++;
		char pad = ' ';
		int width = 0;
		int prec = -1;
		int longCnt = 0;
		if (*fmt == '0') {
			pad = '0';
			fmt++;
		}
		if (*fmt == '*') {
			width = va_arg(ap, int);
			fmt++;
		} else {
			while (*fmt >= '0' && *fmt <= '9') {
				width = width * 10 + (*fmt++ - '0');
			}
		}
		if (*fmt == '.') {
			fmt++;
			if (*fmt == '*') {
				prec = va_arg(ap, int);
				fmt++;
			} else {
				prec = 0;
				while (*fmt >= '0' && *fmt <= '9') {
					prec = prec * 10 + (*fmt++ - '0');
				}
			}
		}
		while (*fmt == 'l') {
			longCnt++;
			fmt++;
		}
		if (*fmt == 'z' || *fmt == 't' || *fmt == 'h' || *fmt == 'j') {
			if (*fmt == 'z' || *fmt == 'j') {
				longCnt = 2;
			}
			fmt++;
		}
		char spec = *fmt ? *fmt++ : '\0';
		if (spec == '%') {
			fmtPut(o, end, '%');
		} else if (spec == 's') {
			const char *s = va_arg(ap, const char *);
			if (!s) {
				s = "(null)";
			}
			int n = 0;
			while (s[n]) {
				n++;
			}
			if (prec >= 0 && n > prec) {
				n = prec;
			}
			for (int i = 0; i < n; i++) {
				fmtPut(o, end, s[i]);
			}
		} else if (spec == 'c') {
			fmtPut(o, end, (char)va_arg(ap, int));
		} else if (spec == 'p') {
			fmtPut(o, end, '0');
			fmtPut(o, end, 'x');
			fmtNum(o, end, (unsigned long)va_arg(ap, void *), 16, false, width, pad, false);
		} else if (spec == 'd' || spec == 'i' || spec == 'u' || spec == 'x' || spec == 'X' || spec == 'o') {
			int base = spec == 'o' ? 8 : (spec == 'x' || spec == 'X' ? 16 : 10);
			bool sig = spec == 'd' || spec == 'i';
			bool neg = false;
			unsigned long long v;
			if (longCnt >= 2) {
				if (sig) {
					long long s = va_arg(ap, long long);
					neg = s < 0;
					v = neg ? (unsigned long long)(-s) : (unsigned long long)s;
				} else {
					v = va_arg(ap, unsigned long long);
				}
			} else if (longCnt == 1) {
				if (sig) {
					long s = va_arg(ap, long);
					neg = s < 0;
					v = neg ? (unsigned long long)(-s) : (unsigned long long)s;
				} else {
					v = va_arg(ap, unsigned long);
				}
			} else if (sig) {
				int s = va_arg(ap, int);
				neg = s < 0;
				v = neg ? (unsigned long long)(-s) : (unsigned long long)s;
			} else {
				v = va_arg(ap, unsigned int);
			}
			fmtNum(o, end, v, base, neg, width, pad, spec == 'X');
		} else if (spec) {
			fmtPut(o, end, '%');
			fmtPut(o, end, spec);
		}
	}
	*o = 0;
	return int(o - out);
}

namespace Logger {
void vfpSanitize() {
	u32 z = 0;
	u32 fpscr = 0x03000000;
	__asm__ __volatile__("vmov d0, %[z], %[z]\n\t"
	                     "vmov d1, %[z], %[z]\n\t"
	                     "vmov d2, %[z], %[z]\n\t"
	                     "vmov d3, %[z], %[z]\n\t"
	                     "vmov d4, %[z], %[z]\n\t"
	                     "vmov d5, %[z], %[z]\n\t"
	                     "vmov d6, %[z], %[z]\n\t"
	                     "vmov d7, %[z], %[z]\n\t"
	                     "vmov d8, %[z], %[z]\n\t"
	                     "vmov d9, %[z], %[z]\n\t"
	                     "vmov d10, %[z], %[z]\n\t"
	                     "vmov d11, %[z], %[z]\n\t"
	                     "vmov d12, %[z], %[z]\n\t"
	                     "vmov d13, %[z], %[z]\n\t"
	                     "vmov d14, %[z], %[z]\n\t"
	                     "vmov d15, %[z], %[z]\n\t"
	                     "vmsr fpscr, %[fpscr]"
	                     :
	                     : [z] "r"(z), [fpscr] "r"(fpscr)
	                     : "d0", "d1", "d2", "d3", "d4", "d5", "d6", "d7", "d8", "d9", "d10", "d11", "d12", "d13",
	                       "d14", "d15", "memory");
}

void init() {
	openLogFile();
	fileLoggingEnabled = true;
}

int format(char *out, int cap, const char *fmt, ...) {
	if (!out || cap <= 0) {
		return 0;
	}
	vfpSanitize();
	va_list args;
	va_start(args, fmt);
	const int n = fmtInt(out, cap, fmt, args);
	va_end(args);
	return n;
}

void log(const char *fmt, ...) {
	vfpSanitize();
	char buffer[1024];
	va_list args;

	va_start(args, fmt);
	fmtInt(buffer, sizeof(buffer), fmt, args);
	va_end(args);

	std::lock_guard<std::mutex> lock(logMutex);
	std::string logLine(buffer);

	logBuffer.push_back(logLine);
	if (logBuffer.size() > MAX_LOG_LINES) {
		logBuffer.pop_front();
	}

	svcOutputDebugString(buffer, strlen(buffer));

	if (fileLoggingEnabled && logFile && ftell(logFile) < MAX_LOG_BYTES) {
		unsigned t = (unsigned)osGetTime();
		char stamp[12];
		int i = 11;
		stamp[i] = 0;
		do {
			stamp[--i] = char('0' + (t % 10u));
			t /= 10u;
		} while (t && i > 0);
		fputs(stamp + i, logFile);
		fputc(' ', logFile);
		fputs(buffer, logFile);
		fputc('\n', logFile);
		fflush(logFile);
	}
}

std::vector<std::string> getRecentLogs() {
	std::lock_guard<std::mutex> lock(logMutex);
	std::vector<std::string> logs;
	for (const auto &line : logBuffer) {
		logs.push_back(line);
	}
	return logs;
}

void setFileLoggingEnabled(bool enabled) {
	std::lock_guard<std::mutex> lock(logMutex);
	fileLoggingEnabled = enabled;
	if (enabled) {
		openLogFile();
	} else {
		closeLogFile();
	}
}

bool isFileLoggingEnabled() {
	std::lock_guard<std::mutex> lock(logMutex);
	return fileLoggingEnabled;
}
} // namespace Logger
