#include "EventLog.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dbghelp.h>

#pragma comment(lib, "dbghelp.lib")

namespace faider::ui {

using namespace juce;

EventLog::EventLog(File folder) : folder_(std::move(folder)) {
    // Older than kDays: gone.
    const Time cutoff = Time::getCurrentTime() - RelativeTime::days(kDays);
    for (const auto& f : folder_.findChildFiles(File::findFiles, false, "faider-*.log"))
        if (f.getLastModificationTime() < cutoff) f.deleteFile();
}

File EventLog::today() const { return folder_.getChildFile("faider-" + Time::getCurrentTime().formatted("%Y-%m-%d") + ".log"); }

void EventLog::add(const String& text, bool problem) {
    const File f = today();
    f.getParentDirectory().createDirectory();
    FileOutputStream out(f);  // (appends)
    if (!out.openedOk()) return;
    out << Time::getCurrentTime().formatted("%H:%M:%S") << (problem ? "  ! " : "  ") << text.replaceCharacters("\r\n", "  ") << "\r\n";
    out.flush();
}

StringArray EventLog::tail(int lines) const {
    StringArray all;
    all.addLines(today().loadFileAsString());
    all.removeEmptyStrings();
    if (all.size() > lines) all.removeRange(0, all.size() - lines);
    return all;
}

namespace crash {

namespace {
File g_folder;

LONG WINAPI onCrash(EXCEPTION_POINTERS* info) {
    // As little as can be done safely here: the dump, then Windows' usual handling.
    if (g_folder != File()) writeDump(g_folder.getChildFile("crash-" + Time::getCurrentTime().formatted("%Y-%m-%d %H-%M-%S") + ".dmp"), info);
    return EXCEPTION_CONTINUE_SEARCH;
}
}  // namespace

void install(const File& folder) {
    g_folder = folder;
    folder.createDirectory();
    // The newest five kept.
    auto dumps = folder.findChildFiles(File::findFiles, false, "crash-*.dmp");
    std::sort(dumps.begin(), dumps.end(), [](const File& a, const File& b) { return a.getLastModificationTime() > b.getLastModificationTime(); });
    for (int i = 5; i < dumps.size(); ++i) dumps.getReference(i).deleteFile();
    SetUnhandledExceptionFilter(onCrash);
}

bool writeDump(const File& file, void* exceptionPointers) {
    file.getParentDirectory().createDirectory();
    HANDLE out = CreateFileW(file.getFullPathName().toWideCharPointer(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (out == INVALID_HANDLE_VALUE) return false;
    MINIDUMP_EXCEPTION_INFORMATION exception{};
    exception.ThreadId = GetCurrentThreadId();
    exception.ExceptionPointers = static_cast<EXCEPTION_POINTERS*>(exceptionPointers);
    exception.ClientPointers = FALSE;
    const BOOL ok = MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), out,
                                      static_cast<MINIDUMP_TYPE>(MiniDumpWithThreadInfo | MiniDumpWithIndirectlyReferencedMemory), exceptionPointers ? &exception : nullptr,
                                      nullptr, nullptr);
    CloseHandle(out);
    return ok == TRUE;
}

File newest(const File& folder) {
    File best;
    for (const auto& f : folder.findChildFiles(File::findFiles, false, "crash-*.dmp"))
        if (best == File() || f.getLastModificationTime() > best.getLastModificationTime()) best = f;
    return best;
}

}  // namespace crash

}  // namespace faider::ui
