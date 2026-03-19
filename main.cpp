#include <iostream>
#include <filesystem>
#include <string>
#include <sstream>
#include <iomanip>
#include <vector>
#include <algorithm>
#include <cstdio>
#include <windows.h>
#include <tlhelp32.h>
#include <random>

namespace fs = std::filesystem;

// рандом
class Random {
public:
    static std::mt19937& Get() {
        static std::random_device rd;
        static std::mt19937 gen(rd());
        return gen;
    }
};

// генератор гуида
std::string GenerateGUID() {
    std::uniform_int_distribution<uint32_t> d32(0, 0xFFFFFFFF);
    std::uniform_int_distribution<uint16_t> d16(0, 0xFFFF);

    std::stringstream ss;
    ss << std::hex << std::setfill('0')
       << std::setw(8) << d32(Random::Get()) << "-"
       << std::setw(4) << d16(Random::Get()) << "-"
       << std::setw(4) << ((d16(Random::Get()) & 0x0FFF) | 0x4000) << "-" // version 4
       << std::setw(4) << ((d16(Random::Get()) & 0x3FFF) | 0x8000) << "-" // variant
       << std::setw(4) << d16(Random::Get())
       << std::setw(8) << d32(Random::Get());

    return ss.str();
}

// мак адреса
std::string GenerateMAC() {
    std::uniform_int_distribution<int> dist(0, 255);

    std::stringstream ss;
    ss << std::hex << std::setfill('0');

    for (int i = 0; i < 6; i++) {
        int byte = dist(Random::Get());

        if (i == 0) {
            // unicast + locally administered
            byte = (byte & 0xFE) | 0x02;
        }

        ss << std::setw(2) << byte;
        if (i != 5) ss << ":";
    }

    return ss.str();
}

// серийник дисков
std::string GenerateDiskSerial() {
    std::uniform_int_distribution<int> hexDist(0, 15);

    std::stringstream ss;
    ss << std::uppercase << std::hex;

    // формат типа: 9C3F-1A2B
    for (int i = 0; i < 4; i++)
        ss << hexDist(Random::Get());

    ss << "-";

    for (int i = 0; i < 4; i++)
        ss << hexDist(Random::Get());

    return ss.str();
}


// функция шоб спросить юзера че делать
// возвращает тру если ввели y
bool AskUser(const std::string& message) {
    std::cout << "[?] Found: " << message << "\n";
    std::cout << "    Delete/Close? (y/n): ";
    char answer;
    std::cin >> answer;
    return (answer == 'y' || answer == 'Y');
}

// вспомогательные функции для сохранения/восстановления даты создания папки
bool GetDirectoryCreationTime(const fs::path& dir, FILETIME& outCreation) {
    // Read creation time without opening the directory handle explicitly
    // (иногда CreateFile может не сработать для защищённых папок).
    WIN32_FILE_ATTRIBUTE_DATA attr;
    if (!GetFileAttributesExW(dir.wstring().c_str(), GetFileExInfoStandard, &attr)) {
        return false;
    }

    outCreation = attr.ftCreationTime;
    return true;
}

bool SetDirectoryCreationTime(const fs::path& dir, const FILETIME& creation) {
    HANDLE hDir = CreateFileW(
        dir.wstring().c_str(),
        FILE_WRITE_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS,
        nullptr);

    if (hDir == INVALID_HANDLE_VALUE) {
        return false;
    }

    bool ok = SetFileTime(hDir, &creation, nullptr, nullptr) != 0;
    CloseHandle(hDir);
    return ok;
}

// преобразует FILETIME в строку вида YYYY-MM-DD HH:MM:SS
std::string FileTimeToString(const FILETIME& ft) {
    SYSTEMTIME stUTC, stLocal;
    FileTimeToSystemTime(&ft, &stUTC);
    SystemTimeToTzSpecificLocalTime(nullptr, &stUTC, &stLocal);

    char buf[64];
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d %02d:%02d:%02d",
                  stLocal.wYear, stLocal.wMonth, stLocal.wDay,
                  stLocal.wHour, stLocal.wMinute, stLocal.wSecond);
    return std::string(buf);
}

// Собирает дату создания для всех директорий в дереве (включая root)
void CollectDirectoryCreationTimes(const fs::path& root, std::vector<std::pair<fs::path, FILETIME>>& outTimes) {
    if (!fs::exists(root) || !fs::is_directory(root)) {
        return;
    }

    FILETIME ft;
    if (GetDirectoryCreationTime(root, ft)) {
        outTimes.emplace_back(root, ft);
    }

    for (auto it = fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied);
         it != fs::recursive_directory_iterator();
         ++it) {
        if (it->is_directory()) {
            if (GetDirectoryCreationTime(it->path(), ft)) {
                outTimes.emplace_back(it->path(), ft);
            }
        }
    }
}

// киляем стим чтоб он не лочил файлы пока мы их удаляем
void KillProcessByName(const std::wstring& processName) {
    HANDLE hSnapShot = CreateToolhelp32Snapshot(TH32CS_SNAPALL, 0);
    PROCESSENTRY32W pEntry;
    pEntry.dwSize = sizeof(pEntry);
    BOOL hRes = Process32FirstW(hSnapShot, &pEntry);

    // крутим цикл по всем процессам винды
    while (hRes) {
        if (processName == pEntry.szExeFile) {

            // конвертим строку шоб консоль не подавилась и не выдала кракозябры
            std::wstring ws(pEntry.szExeFile);
            std::string exeName(ws.begin(), ws.end());

            std::cout << "[!] Found running process: " << exeName << "\n";

            // спрашиваем лить ли процесс
            if (AskUser("Process " + std::string(processName.begin(), processName.end()))) {
                HANDLE hProcess = OpenProcess(PROCESS_TERMINATE, 0, (DWORD)pEntry.th32ProcessID);
                if (hProcess != nullptr) {
                    TerminateProcess(hProcess, 9); // убиваем жестко
                    CloseHandle(hProcess);
                    std::cout << "[+] Process terminated successfully.\n\n";
                }
            } else {
                std::cout << "[*] Skipped process termination.\n\n";
            }
            break; // нашли убили вышли
        }
        hRes = Process32NextW(hSnapShot, &pEntry);
    }
    CloseHandle(hSnapShot);
}

// сносим папки и файлы если они вообще есть
void PromptAndDelete(const fs::path& targetPath, bool preserveCreationTime = false) {
    std::vector<std::pair<fs::path, FILETIME>> creationTimes;

    // Если опция включена, пытаемся сохранить даты создания всех папок в дереве (для директорий)
    if (preserveCreationTime && fs::exists(targetPath) && fs::is_directory(targetPath)) {
        CollectDirectoryCreationTimes(targetPath, creationTimes);
        if (!creationTimes.empty()) {
            std::cout << "[i] Saved creation dates for folders in: " << targetPath.string() << "\n";
            std::cout << "    Root creation time: " << FileTimeToString(creationTimes.front().second) << "\n";
        } else {
            DWORD err = GetLastError();
            std::cout << "[!] Failed to save creation dates for: " << targetPath.string()
                      << " (error " << err << ")\n";
        }
    }

    if (fs::exists(targetPath)) {
        if (AskUser(targetPath.string())) {
            try {
                // ремув алл сносит папку со всей хуйней внутри
                fs::remove_all(targetPath);
                std::cout << "[+] Deleted successfully.\n\n";

                if (preserveCreationTime && !creationTimes.empty()) {
                    // пересоздаем дерево папок и восстанавливаем дату создания для каждой
                    std::sort(creationTimes.begin(), creationTimes.end(), [](auto& a, auto& b) {
                        return std::distance(a.first.begin(), a.first.end()) < std::distance(b.first.begin(), b.first.end());
                    });

                    int debugCount = 0;
                    const int debugMax = 10;
                    for (auto& [path, ft] : creationTimes) {
                        if (!fs::exists(path)) {
                            if (!fs::create_directories(path)) {
                                std::cout << "[-] Failed to recreate folder: " << path.string() << "\n";
                                continue;
                            }
                        }

                        if (!SetDirectoryCreationTime(path, ft)) {
                            DWORD err = GetLastError();
                            std::cout << "[-] Failed to restore creation time for: " << path.string()
                                      << " (error " << err << ")\n";
                        } else if (debugCount < debugMax) {
                            FILETIME verifyFt;
                            if (GetDirectoryCreationTime(path, verifyFt)) {
                                std::cout << "[i] Restored: " << path.string() << " -> "
                                          << FileTimeToString(verifyFt) << "\n";
                            }
                            debugCount++;
                        }
                    }

                    // проверка: читаем назад значение и показываем его
                    {
                        FILETIME verifyFt;
                        if (GetDirectoryCreationTime(targetPath, verifyFt)) {
                            std::cout << "[i] Verified creation time for root: "
                                      << FileTimeToString(verifyFt) << "\n";
                        }
                    }

                    std::cout << "[+] Restored creation dates for: " << targetPath.string() << "\n\n";
                }
            } catch (const fs::filesystem_error& e) {
                // если нет прав вылезет эта херня
                std::cerr << "[-] Failed to delete: " << e.what() << "\n\n";
            }
        } else {
            std::cout << "[*] Skipped.\n\n";
        }
    } else {
        // файла тупо нет забиваем
        std::cout << "[-] Not found: " << targetPath.string() << "\n\n";
    }
}

// чистим следы в реестре
void PromptAndDeleteRegistryKey(HKEY hKeyRoot, LPCWSTR subKey, const std::string& keyNameForLog) {
    HKEY hKey;
    // чекаем есть ли вообще этот ключ шоб зря не спамить ошибками
    if (RegOpenKeyExW(hKeyRoot, subKey, 0, KEY_READ, &hKey) == ERROR_SUCCESS) {
        RegCloseKey(hKey); // закрываем линк
        if (AskUser("Registry key " + keyNameForLog)) {
            // сносим всю ветку нахуй
            LSTATUS status = RegDeleteTreeW(hKeyRoot, subKey);
            if (status == ERROR_SUCCESS) {
                std::cout << "[+] Registry key deleted successfully.\n\n";
            } else {
                // косяк скорее всего нужны права админа
                std::cout << "[-] Failed to delete registry key. Code: " << status << "\n\n";
            }
        } else {
            std::cout << "[*] Skipped.\n\n";
        }
    } else {
         std::cout << "[-] Registry key not found: " << keyNameForLog << "\n\n";
    }
}

// тут короче спуферы будут когда нибудь и ты их дописывать будешь

std::wstring ToWString(const std::string& s) {
    return std::wstring(s.begin(), s.end());
}

bool SetRegistryStringValue(HKEY hKeyRoot, LPCWSTR subKey, LPCWSTR valueName, const std::wstring& value) {
    HKEY hKey;
    LSTATUS status = RegCreateKeyExW(
        hKeyRoot,
        subKey,
        0,
        nullptr,
        REG_OPTION_NON_VOLATILE,
        KEY_SET_VALUE | KEY_WOW64_64KEY,
        nullptr,
        &hKey,
        nullptr);

    if (status != ERROR_SUCCESS) {
        return false;
    }

    status = RegSetValueExW(
        hKey,
        valueName,
        0,
        REG_SZ,
        reinterpret_cast<const BYTE*>(value.c_str()),
        static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));

    RegCloseKey(hKey);
    return status == ERROR_SUCCESS;
}

void SpoofMachineGUID() {
    std::cout << "[*] Calling SpoofMachineGUID()...\n";

    std::string newGuid = GenerateGUID();
    std::wstring wGuid = ToWString(newGuid);

    std::cout << "[*] New GUID: " << newGuid << "\n";

    const wchar_t* machineGuidKey = L"SOFTWARE\\Microsoft\\Cryptography";
    if (SetRegistryStringValue(HKEY_LOCAL_MACHINE, machineGuidKey, L"MachineGuid", wGuid)) {
        std::cout << "[+] Machine GUID spoofed in registry.\n";
    } else {
        std::cout << "[-] Failed to spoof Machine GUID (requires admin).\n";
    }
}

void SpoofMAC() {
    std::cout << "[*] Calling SpoofMAC()...\n";

    std::string mac = GenerateMAC();
    std::string macNoSep;
    for (char c : mac) {
        if (c != ':' && c != '-') {
            macNoSep += c;
        }
    }

    std::cout << "[*] Generated MAC: " << mac << "\n";

    // Пытаемся прописать MAC в реестр для всех сетевых адаптеров.
    const std::wstring classKey = L"SYSTEM\\CurrentControlSet\\Control\\Class\\{4d36e972-e325-11ce-bfc1-08002be10318}";
    HKEY hClassKey;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, classKey.c_str(), 0, KEY_READ | KEY_WOW64_64KEY, &hClassKey) != ERROR_SUCCESS) {
        std::cout << "[-] Failed to open network adapters registry key.\n";
        return;
    }

    DWORD index = 0;
    WCHAR subKeyName[256];
    DWORD subKeyNameSize = _countof(subKeyName);
    while (RegEnumKeyExW(hClassKey, index, subKeyName, &subKeyNameSize, nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS) {
        std::wstring adapterKey = classKey + L"\\" + subKeyName;
        if (SetRegistryStringValue(HKEY_LOCAL_MACHINE, adapterKey.c_str(), L"NetworkAddress", ToWString(macNoSep))) {
            std::wcout << L"[+] Spoofed MAC in registry for adapter key: " << adapterKey << L"\n";
        }
        index++;
        subKeyNameSize = _countof(subKeyName);
    }

    RegCloseKey(hClassKey);

    std::cout << "[!] NOTE: Changes usually take effect after disabling/enabling the adapter or reboot.\n";
}

void SpoofHWID() {
    std::cout << "[*] Calling SpoofHWID()...\n";

    std::string serial = GenerateDiskSerial();
    std::wstring wSerial = ToWString(serial);

    std::cout << "[*] Generated disk serial (used as HWID): " << serial << "\n";

    const wchar_t* hwProfileKey = L"SYSTEM\\CurrentControlSet\\Control\\IDConfigDB\\Hardware Profiles\\0001";
    if (SetRegistryStringValue(HKEY_LOCAL_MACHINE, hwProfileKey, L"HwProfileGuid", wSerial)) {
        std::cout << "[+] HWID spoofed in registry.\n";
    } else {
        std::cout << "[-] Failed to spoof HWID (requires admin).\n";
    }
}

// ну тут старт проги и так понятно
int main() {
    // чтобы русский текст в консоли не выглядел как кракозябры
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);

    std::cout << "=== Dota Spoofer ===\n\n";

    // опционально: сохранять дату создания папок стима при пересоздании
    bool preserveSteamFolderCreationTime = false;
    std::cout << "[?] Preserve creation date of Steam folders when recreating? (y/n): ";
    char preserveAnswer;
    std::cin >> preserveAnswer;
    preserveSteamFolderCreationTime = (preserveAnswer == 'y' || preserveAnswer == 'Y');

    // гасим стим
    KillProcessByName(L"steam.exe");

    // хардкодим путь к стиму искать его через реестр долго
    // если у юзера на диске д то сам виноват пусть меняет путь
    std::string steamInstallPathStr = "C:\\Program Files (x86)\\Steam";
    fs::path steamInstallPath = steamInstallPathStr;

    std::cout << "--- Checking Steam root folder ---\n";

    // чистим мусорные папки
    PromptAndDelete(steamInstallPath / "appcache", preserveSteamFolderCreationTime);
    PromptAndDelete(steamInstallPath / "userdata", preserveSteamFolderCreationTime);

    // выпиливаем скрытые файлы авторизации ссфн
    // костыль но работает ищет все файлы которые начинаются на ssfn
    if (fs::exists(steamInstallPath)) {
        for (const auto& entry : fs::directory_iterator(steamInstallPath)) {
            std::string filename = entry.path().filename().string();
            if (filename.find("ssfn") == 0) {
                PromptAndDelete(entry.path(), preserveSteamFolderCreationTime);
            }
        }
    }

    std::cout << "--- Checking AppData folder ---\n";

    // достаем путь до локал аппдаты
    const char* localAppData = std::getenv("LOCALAPPDATA");
    if (localAppData != nullptr) {
        fs::path appDataSteam = fs::path(localAppData) / "Steam";
        PromptAndDelete(appDataSteam, preserveSteamFolderCreationTime);
    } else {
        // хз как такое может быть но мало ли винда кривая
        std::cout << "[-] Error: LOCALAPPDATA environment variable not found.\n\n";
    }

    std::cout << "--- Checking registry keys ---\n";

    // удаляем валвовские ветки из реестра
    PromptAndDeleteRegistryKey(HKEY_CURRENT_USER, L"Software\\Valve", "HKCU\\Software\\Valve");
    PromptAndDeleteRegistryKey(HKEY_LOCAL_MACHINE, L"SOFTWARE\\WOW6432Node\\Valve", "HKLM\\SOFTWARE\\WOW6432Node\\Valve");

    std::cout << "--- Hardware spoofing stage ---\n";

    // фейк методы
    SpoofMachineGUID();
    SpoofMAC();
    SpoofHWID();

    std::cout << "=== Cleanup finished. Reboot is recommended. ===\n";

    // шоб консоль сразу не схлопнулась
    system("pause");
    return 0;
}