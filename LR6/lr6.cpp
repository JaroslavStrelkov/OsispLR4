#define UNICODE
#define _UNICODE
#include <windows.h>
#include <iostream>
#include <fstream>
#include <vector>
#include <string>
#include <sstream>
#include <iomanip>
#include <chrono>
#include <filesystem>
#include <algorithm>
#include <cstdint>

#pragma comment(lib, "Advapi32.lib")

struct Record {
    std::wstring name;
    DWORD type = 0;
    std::vector<BYTE> data;
};

static std::wstring basePath(DWORD studentId, const std::wstring& runId) {
    return L"Software\\OSiSP\\Lab06\\Student_" + std::to_wstring(studentId) + L"\\Run_" + runId;
}
static std::wstring widen(const std::string& s) { return std::wstring(s.begin(), s.end()); }
static std::string narrow(const std::wstring& s) { return std::string(s.begin(), s.end()); }

static void logLine(const std::wstring& file, const std::string& op,
    const std::wstring& object, const std::string& result, LONG code = 0) {
    SYSTEMTIME st{}; GetLocalTime(&st);
    std::wofstream out(file, std::ios::app);
    out << L"[" << std::setfill(L'0') << std::setw(2) << st.wHour << L":"
        << std::setw(2) << st.wMinute << L":" << std::setw(2) << st.wSecond
        << L"." << std::setw(3) << st.wMilliseconds << L"] "
        << widen(op) << L" object=\"" << object << L"\" result=" << widen(result)
        << L" code=" << code << L"\n";
}
static void showError(const wchar_t* fn, LONG code, const std::wstring& operation) {
    wchar_t* msg = nullptr;
    FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
        FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, code, 0,
        reinterpret_cast<LPWSTR>(&msg), 0, nullptr);
    std::wcerr << L"[ERROR] " << fn << L", code=" << code
        << L", message=" << (msg ? msg : L"unknown")
        << L", operation=" << operation << L"\n";
    if (msg) LocalFree(msg);
}
static bool writeBackup(const std::wstring& path, const std::vector<Record>& records) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    const char magic[8] = { 'O','S','I','S','P','1','2','\0' };
    uint32_t count = static_cast<uint32_t>(records.size());
    f.write(magic, sizeof(magic)); f.write(reinterpret_cast<char*>(&count), sizeof(count));
    for (const auto& r : records) {
        uint32_t chars = static_cast<uint32_t>(r.name.size());
        uint32_t bytes = static_cast<uint32_t>(r.data.size());
        f.write(reinterpret_cast<const char*>(&chars), sizeof(chars));
        f.write(reinterpret_cast<const char*>(r.name.data()), chars * sizeof(wchar_t));
        f.write(reinterpret_cast<const char*>(&r.type), sizeof(r.type));
        f.write(reinterpret_cast<const char*>(&bytes), sizeof(bytes));
        if (bytes) f.write(reinterpret_cast<const char*>(r.data.data()), bytes);
    }
    return f.good();
}
static bool readBackup(const std::wstring& path, std::vector<Record>& records) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    char magic[8]{}; uint32_t count = 0;
    f.read(magic, sizeof(magic)); f.read(reinterpret_cast<char*>(&count), sizeof(count));
    if (!f || std::string(magic, magic + 7) != "OSISP12" || count > 100000) return false;
    records.clear();
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t chars = 0, bytes = 0; Record r;
        f.read(reinterpret_cast<char*>(&chars), sizeof(chars));
        if (!f || chars > 32768) return false;
        r.name.resize(chars);
        f.read(reinterpret_cast<char*>(r.name.data()), chars * sizeof(wchar_t));
        f.read(reinterpret_cast<char*>(&r.type), sizeof(r.type));
        f.read(reinterpret_cast<char*>(&bytes), sizeof(bytes));
        if (!f || bytes > 16 * 1024 * 1024) return false;
        r.data.resize(bytes);
        if (bytes) f.read(reinterpret_cast<char*>(r.data.data()), bytes);
        if (!f) return false;
        records.push_back(std::move(r));
    }
    return true;
}
static bool createData(HKEY key, DWORD count, DWORD seed, const std::wstring& log) {
    for (DWORD i = 0; i < count; ++i) {
        std::wstringstream n; n << L"Item_" << std::setw(4) << std::setfill(L'0') << i;
        std::wstring name = n.str();
        DWORD v = seed + i;
        LONG rc = RegSetValueExW(key, name.c_str(), 0, REG_DWORD,
            reinterpret_cast<const BYTE*>(&v), sizeof(v));
        if (rc != ERROR_SUCCESS) { showError(L"RegSetValueExW", rc, L"create test value"); return false; }
        logLine(log, "REG_SET", name, "OK");
    }
    return true;
}
static bool collect(HKEY key, std::vector<Record>& records) {
    DWORD count = 0, maxName = 0;
    LONG rc = RegQueryInfoKeyW(key, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
        &count, &maxName, nullptr, nullptr, nullptr);
    if (rc != ERROR_SUCCESS) { showError(L"RegQueryInfoKeyW", rc, L"count values"); return false; }
    std::vector<wchar_t> name(maxName + 2);
    for (DWORD i = 0; i < count; ++i) {
        DWORD nlen = static_cast<DWORD>(name.size()), type = 0, size = 0;
        rc = RegEnumValueW(key, i, name.data(), &nlen, nullptr, &type, nullptr, &size);
        if (rc != ERROR_SUCCESS) { showError(L"RegEnumValueW", rc, L"enumerate value"); return false; }
        Record r; r.name.assign(name.data(), nlen); r.type = type; r.data.resize(size);
        DWORD actual = size, actualName = static_cast<DWORD>(name.size());
        rc = RegQueryValueExW(key, r.name.c_str(), nullptr, &r.type, r.data.data(), &actual);
        if (rc != ERROR_SUCCESS) { showError(L"RegQueryValueExW", rc, L"read value"); return false; }
        r.data.resize(actual); records.push_back(std::move(r));
    }
    return true;
}
static bool restoreRecords(HKEY key, const std::vector<Record>& records, const std::wstring& log) {
    for (const auto& r : records) {
        LONG rc = RegSetValueExW(key, r.name.c_str(), 0, r.type,
            r.data.empty() ? nullptr : r.data.data(),
            static_cast<DWORD>(r.data.size()));
        if (rc != ERROR_SUCCESS) { showError(L"RegSetValueExW", rc, L"restore value"); return false; }
        logLine(log, "REG_RESTORE", r.name, "OK");
    }
    return true;
}
static std::wstring makeRunId() {
    SYSTEMTIME s{}; GetLocalTime(&s); std::wstringstream x;
    x << s.wYear << std::setw(2) << std::setfill(L'0') << s.wMonth
        << std::setw(2) << s.wDay << L"_" << std::setw(2) << s.wHour
        << std::setw(2) << s.wMinute << std::setw(2) << s.wSecond
        << L"_" << s.wMilliseconds;
    return x.str();
}
static double elapsedMs(LARGE_INTEGER a, LARGE_INTEGER b, LARGE_INTEGER freq) {
    return 1000.0 * double(b.QuadPart - a.QuadPart) / double(freq.QuadPart);
}
static bool runOne(DWORD student, DWORD count, DWORD seed, int failAfter,
    const std::wstring& outDir, bool confirm) {
    std::wstring run = makeRunId(), rel = basePath(student, run);
    std::wstring log = outDir + L"\\activity_" + run + L".log";
    std::wstring backup = outDir + L"\\backup_" + run + L".bin";
    HKEY root = nullptr, data = nullptr;
    LONG rc = RegCreateKeyExW(HKEY_CURRENT_USER, rel.c_str(), 0, nullptr, 0,
        KEY_READ | KEY_WRITE, nullptr, &root, nullptr);
    if (rc != ERROR_SUCCESS) { showError(L"RegCreateKeyExW", rc, L"create isolated lab tree"); return false; }
    logLine(log, "REG_CREATE", rel, "OK");
    rc = RegCreateKeyExW(root, L"Data", 0, nullptr, 0, KEY_READ | KEY_WRITE, nullptr, &data, nullptr);
    if (rc != ERROR_SUCCESS) { showError(L"RegCreateKeyExW", rc, L"create Data key"); RegCloseKey(root); return false; }
    if (!createData(data, count, seed, log)) { RegCloseKey(data); RegCloseKey(root); return false; }

    std::vector<Record> records;
    if (!collect(data, records)) { RegCloseKey(data); RegCloseKey(root); return false; }
    if (!writeBackup(backup, records)) {
        std::wcerr << L"Cannot write backup file: " << backup << L"\n";
        RegCloseKey(data); RegCloseKey(root); return false;
    }
    logLine(log, "BACKUP", backup, "OK");
    std::wcout << L"\nRun ID: " << run << L"\nRegistry: HKCU\\" << rel
        << L"\\Data\nObjects in deletion plan: " << records.size()
        << L"\nBackup: " << backup << L"\n\nDeletion plan (first 20):\n";
    for (size_t i = 0; i < std::min<size_t>(20, records.size()); ++i)
        std::wcout << L"  " << records[i].name << L" (type=" << records[i].type
        << L", bytes=" << records[i].data.size() << L")\n";
    if (records.size() > 20) std::wcout << L"  ... total " << records.size() << L" values\n";
    if (!confirm) {
        std::wcout << L"\nDry-run: deletion was not performed. Re-run with --yes to apply.\n";
        RegCloseKey(data); RegCloseKey(root); return true;
    }
    std::wcout << L"\nDelete the listed values? Type YES: ";
    std::wstring answer; std::wcin >> answer;
    if (answer != L"YES") {
        std::wcout << L"Cancelled. No values deleted.\n";
        RegCloseKey(data); RegCloseKey(root); return true;
    }
    LARGE_INTEGER f{}, t1{}, t2{}; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t1);
    DWORD deleted = 0; bool failed = false;
    for (const auto& r : records) {
        if (failAfter >= 0 && static_cast<int>(deleted) >= failAfter) {
            failed = true; rc = ERROR_OPERATION_ABORTED;
            std::wcout << L"\n[ERROR] Batch interrupted after " << deleted << L" deletions.\n";
            break;
        }
        rc = RegDeleteValueW(data, r.name.c_str());
        if (rc != ERROR_SUCCESS) { showError(L"RegDeleteValueW", rc, L"delete planned value"); failed = true; break; }
        ++deleted; logLine(log, "REG_DELETE", r.name, "OK");
    }
    QueryPerformanceCounter(&t2);
    double ms = elapsedMs(t1, t2, f);
    if (failed) logLine(log, "DELETE_BATCH", rel, "SIMULATED_OR_REAL_ERROR", rc);
    else logLine(log, "DELETE_BATCH", rel, "OK");
    std::wcout << L"\nDeleted: " << deleted << L"/" << count
        << L"\nDeletion time: " << std::fixed << std::setprecision(4) << ms << L" ms\n";
    std::wcout << L"To restore: " << std::wstring(L"lr6.exe restore --student-id ")
        << student << L" --run-id " << run << L" --backup \"" << backup << L"\"\n";
    RegCloseKey(data); RegCloseKey(root);
    return true;
}
static bool restore(DWORD student, const std::wstring& run, const std::wstring& backup,
    const std::wstring& outDir) {
    std::vector<Record> records;
    if (!readBackup(backup, records)) { std::wcerr << L"Backup is invalid or unreadable.\n"; return false; }
    std::wstring rel = basePath(student, run), log = outDir + L"\\restore_" + run + L".log";
    HKEY key = nullptr;
    LONG rc = RegOpenKeyExW(HKEY_CURRENT_USER, (rel + L"\\Data").c_str(), 0, KEY_READ | KEY_WRITE, &key);
    if (rc != ERROR_SUCCESS) { showError(L"RegOpenKeyExW", rc, L"open lab Data key for restore"); return false; }
    bool ok = restoreRecords(key, records, log);
    RegCloseKey(key);
    std::wcout << (ok ? L"Restore completed." : L"Restore failed.") << L" Restored records: " << records.size() << L"\n";
    return ok;
}
static void usage() {
    std::wcout << L"LR6 Variant 12 - safe registry cleanup with rollback\n"
        L"Commands:\n"
        L"  lr6.exe run --student-id N --count 10|50|100 --seed N [--fail-after K] [--dry-run]\n"
        L"  lr6.exe restore --student-id N --run-id ID --backup FILE\n"
        L"  lr6.exe benchmark --student-id N --seed N [--repeats 3]\n"
        L"All writes/deletes are confined to HKCU\\\\Software\\\\OSiSP\\\\Lab06\\\\Student_N\\\\Run_ID.\n";
}
int wmain(int argc, wchar_t* argv[]) {
    if (argc < 2) { usage(); return 1; }
    std::wstring cmd = argv[1], outDir = L"results";
    DWORD student = 1, count = 10, seed = 1097, repeats = 3; int failAfter = -1;
    std::wstring run, backup; bool yes = false;
    std::filesystem::create_directories(outDir);
    for (int i = 2; i < argc; ++i) {
        std::wstring a = argv[i];
        auto next = [&]()->std::wstring { return (i + 1 < argc) ? argv[++i] : L""; };
        if (a == L"--student-id") student = std::stoul(next());
        else if (a == L"--count") count = std::stoul(next());
        else if (a == L"--seed") seed = std::stoul(next());
        else if (a == L"--fail-after") failAfter = std::stoi(next());
        else if (a == L"--run-id") run = next();
        else if (a == L"--backup") backup = next();
        else if (a == L"--repeats") repeats = std::stoul(next());
        else if (a == L"--yes") yes = true;
        else if (a == L"--dry-run") yes = false;
        else if (a == L"--out") outDir = next();
    }
    if (student < 1 || student>999 || (cmd == L"run" && count != 10 && count != 50 && count != 100)) {
        std::wcerr << L"Invalid student ID or object count.\n"; return 2;
    }
    if (cmd == L"run") return runOne(student, count, seed, failAfter, outDir, yes) ? 0 : 3;
    if (cmd == L"restore") {
        if (run.empty() || backup.empty()) { usage(); return 2; }
        return restore(student, run, backup, outDir) ? 0 : 4;
    }
    if (cmd == L"benchmark") {
        if (repeats < 3) { std::wcerr << L"At least 3 repeats are required.\n"; return 2; }
        std::wofstream csv(outDir + L"\\results.csv", std::ios::app);
        if (!csv) { std::wcerr << L"Cannot open results.csv\n"; return 5; }
        if (std::filesystem::file_size(outDir + L"\\results.csv") == 0)
            csv << L"count,repeat,seed,deleted,duration_ms,scenario\n";
        for (DWORD n : {10u, 50u, 100u}) for (DWORD r = 1; r <= repeats; ++r) {
            std::wstring runId = makeRunId(), rel = basePath(student, runId);
            HKEY root = nullptr, key = nullptr;
            LONG rc = RegCreateKeyExW(HKEY_CURRENT_USER, rel.c_str(), 0, nullptr, 0, KEY_READ | KEY_WRITE, nullptr, &root, nullptr);
            if (rc != ERROR_SUCCESS) { showError(L"RegCreateKeyExW", rc, L"benchmark root"); continue; }
            rc = RegCreateKeyExW(root, L"Data", 0, nullptr, 0, KEY_READ | KEY_WRITE, nullptr, &key, nullptr);
            if (rc != ERROR_SUCCESS) { RegCloseKey(root); continue; }
            std::wstring log = outDir + L"\\bench_" + runId + L".log";
            if (!createData(key, n, seed, log)) { RegCloseKey(key); RegCloseKey(root); continue; }
            std::vector<Record> rec; if (!collect(key, rec)) { RegCloseKey(key); RegCloseKey(root); continue; }
            std::wstring bak = outDir + L"\\bench_backup_" + runId + L".bin";
            if (!writeBackup(bak, rec)) { RegCloseKey(key); RegCloseKey(root); continue; }
            LARGE_INTEGER f{}, a{}, b{}; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&a);
            DWORD deleted = 0;
            for (const auto& x : rec) {
                rc = RegDeleteValueW(key, x.name.c_str()); if (rc != ERROR_SUCCESS) break; ++deleted;
            }
            QueryPerformanceCounter(&b);
            double ms = elapsedMs(a, b, f);
            csv << n << L"," << r << L"," << seed << L"," << deleted << L","
                << std::fixed << std::setprecision(6) << ms << L",full\n";
            csv.flush();
            std::wcout << L"count=" << n << L" repeat=" << r << L" deleted=" << deleted
                << L" time_ms=" << ms << L" backup=" << bak << L"\n";
            RegCloseKey(key); RegCloseKey(root);
        }
        csv.close();
        std::wcout << L"Benchmark data saved to " << outDir << L"\\results.csv\n";
        return 0;
    }
    usage(); return 1;
}
