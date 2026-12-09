#ifndef CLUSTERMAN_SECRETBOX_H
#define CLUSTERMAN_SECRETBOX_H

/*
 * Cluster Manager password encryption (clusterman-only, header-only)
 * -----------------------------------------------------------------
 *
 * Replaces the "shift every character by 2" scheme (encrypt_str /
 * decrypt_str in utils/tools.h) for rave_server.db_admin_password.
 *
 * Stored format
 *   {cm2:<key id>}<base64( nonce[12] | ciphertext | tag[16] )>
 *   AES-256-GCM, a fresh random nonce per value. <key id> is the first
 *   8 hex digits of SHA-256(key), so a value encrypted with a different key
 *   is reported as such instead of decrypting to garbage.
 *   Anything without the "{cm2:" prefix is a legacy value and is decoded
 *   with the old character shift, so existing rows keep working until
 *   they are migrated (see ClusterController::migrate_server_passwords).
 *
 * The key
 *   32 random bytes, created on first use on a Cluster Manager PC and saved
 *   in %LOCALAPPDATA%\Baryonic\ClusterManager\cluster.key, wrapped with
 *   Windows DPAPI (current Windows user), so the file is useless if copied
 *   to another account or PC.
 *   Every PC that runs Cluster Manager against the same cluster database
 *   needs the same key: export it on the first PC (passphrase protected,
 *   PBKDF2-SHA256 + AES-256-GCM) and import it on the others.
 *
 * Only Windows CNG (bcrypt) and DPAPI (crypt32) are used, both part of
 * Windows. The #pragma comment lines link them for MSVC, so no project
 * file has to change.
 */

#include <windows.h>
#include <shlobj.h>
#include <bcrypt.h>
#include <wincrypt.h>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

#ifdef _MSC_VER
#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "crypt32.lib")
#pragma comment(lib, "shell32.lib")
#endif

#ifndef NT_SUCCESS
#define NT_SUCCESS(status) (((NTSTATUS)(status)) >= 0)
#endif

namespace ClusterManager {
namespace Secrets
{
    using Bytes = std::vector<std::uint8_t>;

    class SecretError : public std::runtime_error
    {
    public:
        using std::runtime_error::runtime_error;
    };

    // Thrown when there is no key on this PC, or the value was encrypted
    // with another PC's key. The UI offers "Import key..." for these.
    class MissingKeyError : public SecretError
    {
    public:
        using SecretError::SecretError;
    };

    static constexpr const char* kPrefix = "{cm2:";
    static constexpr std::size_t kKeySize = 32;
    static constexpr std::size_t kNonceSize = 12;
    static constexpr std::size_t kTagSize = 16;
    static constexpr std::size_t kSaltSize = 16;
    static constexpr unsigned long long kPbkdf2Iterations = 310000;
    static constexpr const char kExportMagic[8] = {'C','M','K','E','Y','0','1','\0'};

    namespace detail
    {
        inline void check(NTSTATUS status, const char* what)
        {
            if (!NT_SUCCESS(status))
                throw SecretError(std::string("Windows crypto call failed: ") + what);
        }

        inline void wipe(Bytes& b)
        {
            if (!b.empty())
                SecureZeroMemory(b.data(), b.size());
        }

        inline void wipe(std::string& s)
        {
            if (!s.empty())
                SecureZeroMemory(&s[0], s.size());
        }

        inline Bytes random_bytes(std::size_t n)
        {
            Bytes out(n);
            check(BCryptGenRandom(nullptr, out.data(), static_cast<ULONG>(n),
                                  BCRYPT_USE_SYSTEM_PREFERRED_RNG), "BCryptGenRandom");
            return out;
        }

        inline Bytes sha256(const Bytes& data)
        {
            BCRYPT_ALG_HANDLE alg = nullptr;
            check(BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0), "open SHA256");
            Bytes digest(32);
            NTSTATUS st = BCryptHash(alg, nullptr, 0, const_cast<PUCHAR>(data.data()),
                                     static_cast<ULONG>(data.size()), digest.data(),
                                     static_cast<ULONG>(digest.size()));
            BCryptCloseAlgorithmProvider(alg, 0);
            check(st, "BCryptHash");
            return digest;
        }

        inline std::string hex(const Bytes& b, std::size_t count)
        {
            static const char* digits = "0123456789abcdef";
            std::string out;
            for (std::size_t i = 0; i < count && i < b.size(); ++i) {
                out += digits[b[i] >> 4];
                out += digits[b[i] & 0x0f];
            }
            return out;
        }

        inline std::string base64_encode(const Bytes& in)
        {
            static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
            std::string out;
            std::size_t i = 0;
            for (; i + 2 < in.size(); i += 3) {
                std::uint32_t v = (in[i] << 16) | (in[i+1] << 8) | in[i+2];
                out += t[(v >> 18) & 63]; out += t[(v >> 12) & 63];
                out += t[(v >> 6) & 63];  out += t[v & 63];
            }
            if (i + 1 == in.size()) {
                std::uint32_t v = in[i] << 16;
                out += t[(v >> 18) & 63]; out += t[(v >> 12) & 63]; out += "==";
            } else if (i + 2 == in.size()) {
                std::uint32_t v = (in[i] << 16) | (in[i+1] << 8);
                out += t[(v >> 18) & 63]; out += t[(v >> 12) & 63];
                out += t[(v >> 6) & 63];  out += '=';
            }
            return out;
        }

        inline bool base64_decode(const std::string& in, Bytes& out)
        {
            auto val = [](char c) -> int {
                if (c >= 'A' && c <= 'Z') return c - 'A';
                if (c >= 'a' && c <= 'z') return c - 'a' + 26;
                if (c >= '0' && c <= '9') return c - '0' + 52;
                if (c == '+') return 62;
                if (c == '/') return 63;
                return -1;
            };
            if (in.size() % 4 != 0)
                return false;
            out.clear();
            for (std::size_t i = 0; i < in.size(); i += 4) {
                int a = val(in[i]), b = val(in[i+1]);
                if (a < 0 || b < 0) return false;
                std::uint32_t v = (a << 18) | (b << 12);
                out.push_back(static_cast<std::uint8_t>((v >> 16) & 0xff));
                if (in[i+2] != '=') {
                    int c = val(in[i+2]); if (c < 0) return false;
                    v |= c << 6;
                    out.push_back(static_cast<std::uint8_t>((v >> 8) & 0xff));
                    if (in[i+3] != '=') {
                        int d = val(in[i+3]); if (d < 0) return false;
                        v |= d;
                        out.push_back(static_cast<std::uint8_t>(v & 0xff));
                    } else if (i + 4 != in.size()) {
                        return false;
                    }
                } else if (in[i+3] != '=' || i + 4 != in.size()) {
                    return false;
                }
            }
            return true;
        }

        // AES-256-GCM. Returns nonce | ciphertext | tag.
        inline Bytes aes_gcm_encrypt(const Bytes& key, const Bytes& plain)
        {
            BCRYPT_ALG_HANDLE alg = nullptr;
            BCRYPT_KEY_HANDLE hkey = nullptr;
            check(BCryptOpenAlgorithmProvider(&alg, BCRYPT_AES_ALGORITHM, nullptr, 0), "open AES");

            Bytes nonce = random_bytes(kNonceSize);
            Bytes tag(kTagSize);
            Bytes cipher(plain.size());
            NTSTATUS st = BCryptSetProperty(alg, BCRYPT_CHAINING_MODE,
                                            (PUCHAR)BCRYPT_CHAIN_MODE_GCM,
                                            sizeof(BCRYPT_CHAIN_MODE_GCM), 0);
            if (NT_SUCCESS(st))
                st = BCryptGenerateSymmetricKey(alg, &hkey, nullptr, 0, const_cast<PUCHAR>(key.data()),
                                                static_cast<ULONG>(key.size()), 0);
            if (NT_SUCCESS(st)) {
                BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
                BCRYPT_INIT_AUTH_MODE_INFO(info);
                info.pbNonce = nonce.data();
                info.cbNonce = static_cast<ULONG>(nonce.size());
                info.pbTag = tag.data();
                info.cbTag = static_cast<ULONG>(tag.size());
                ULONG written = 0;
                st = BCryptEncrypt(hkey, const_cast<PUCHAR>(plain.data()), static_cast<ULONG>(plain.size()),
                                   &info, nullptr, 0, cipher.data(), static_cast<ULONG>(cipher.size()),
                                   &written, 0);
            }
            if (hkey) BCryptDestroyKey(hkey);
            BCryptCloseAlgorithmProvider(alg, 0);
            check(st, "AES-GCM encrypt");

            Bytes out;
            out.reserve(nonce.size() + cipher.size() + tag.size());
            out.insert(out.end(), nonce.begin(), nonce.end());
            out.insert(out.end(), cipher.begin(), cipher.end());
            out.insert(out.end(), tag.begin(), tag.end());
            return out;
        }

        // Returns false if the data was changed or the key is wrong.
        inline bool aes_gcm_decrypt(const Bytes& key, const Bytes& blob, Bytes& plain)
        {
            if (blob.size() < kNonceSize + kTagSize)
                return false;

            Bytes nonce(blob.begin(), blob.begin() + kNonceSize);
            Bytes tag(blob.end() - kTagSize, blob.end());
            Bytes cipher(blob.begin() + kNonceSize, blob.end() - kTagSize);
            plain.assign(cipher.size(), 0);

            BCRYPT_ALG_HANDLE alg = nullptr;
            BCRYPT_KEY_HANDLE hkey = nullptr;
            check(BCryptOpenAlgorithmProvider(&alg, BCRYPT_AES_ALGORITHM, nullptr, 0), "open AES");
            NTSTATUS st = BCryptSetProperty(alg, BCRYPT_CHAINING_MODE,
                                            (PUCHAR)BCRYPT_CHAIN_MODE_GCM,
                                            sizeof(BCRYPT_CHAIN_MODE_GCM), 0);
            if (NT_SUCCESS(st))
                st = BCryptGenerateSymmetricKey(alg, &hkey, nullptr, 0, const_cast<PUCHAR>(key.data()),
                                                static_cast<ULONG>(key.size()), 0);
            bool ok = false;
            if (NT_SUCCESS(st)) {
                BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
                BCRYPT_INIT_AUTH_MODE_INFO(info);
                info.pbNonce = nonce.data();
                info.cbNonce = static_cast<ULONG>(nonce.size());
                info.pbTag = tag.data();
                info.cbTag = static_cast<ULONG>(tag.size());
                ULONG written = 0;
                NTSTATUS dst = BCryptDecrypt(hkey, cipher.data(), static_cast<ULONG>(cipher.size()),
                                             &info, nullptr, 0, plain.data(),
                                             static_cast<ULONG>(plain.size()), &written, 0);
                ok = NT_SUCCESS(dst);
            }
            if (hkey) BCryptDestroyKey(hkey);
            BCryptCloseAlgorithmProvider(alg, 0);
            check(st, "AES-GCM setup");
            if (!ok)
                wipe(plain);
            return ok;
        }

        inline Bytes pbkdf2_sha256(const std::string& passphrase, const Bytes& salt,
                                   unsigned long long iterations)
        {
            BCRYPT_ALG_HANDLE alg = nullptr;
            check(BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr,
                                              BCRYPT_ALG_HANDLE_HMAC_FLAG), "open HMAC-SHA256");
            Bytes out(kKeySize);
            NTSTATUS st = BCryptDeriveKeyPBKDF2(alg, (PUCHAR)passphrase.data(), static_cast<ULONG>(passphrase.size()),
                                                const_cast<PUCHAR>(salt.data()), static_cast<ULONG>(salt.size()),
                                                iterations, out.data(), static_cast<ULONG>(out.size()), 0);
            BCryptCloseAlgorithmProvider(alg, 0);
            check(st, "PBKDF2");
            return out;
        }

        inline Bytes dpapi_protect(const Bytes& in)
        {
            DATA_BLOB src{static_cast<DWORD>(in.size()), const_cast<BYTE*>(in.data())};
            DATA_BLOB dst{0, nullptr};
            if (!CryptProtectData(&src, L"Cluster Manager key", nullptr, nullptr, nullptr,
                                  CRYPTPROTECT_UI_FORBIDDEN, &dst))
                throw SecretError("Windows could not protect the Cluster Manager key (CryptProtectData).");
            Bytes out(dst.pbData, dst.pbData + dst.cbData);
            LocalFree(dst.pbData);
            return out;
        }

        inline Bytes dpapi_unprotect(const Bytes& in)
        {
            DATA_BLOB src{static_cast<DWORD>(in.size()), const_cast<BYTE*>(in.data())};
            DATA_BLOB dst{0, nullptr};
            if (!CryptUnprotectData(&src, nullptr, nullptr, nullptr, nullptr,
                                    CRYPTPROTECT_UI_FORBIDDEN, &dst))
                throw MissingKeyError("The Cluster Manager key on this PC belongs to another Windows user. "
                                      "Import the key for this user.");
            Bytes out(dst.pbData, dst.pbData + dst.cbData);
            SecureZeroMemory(dst.pbData, dst.cbData);
            LocalFree(dst.pbData);
            return out;
        }

        // Paths are wide strings handled with plain Win32 calls, so this
        // header does not depend on <filesystem> or the C++ standard level.
        inline std::string narrow(const std::wstring& w)
        {
            if (w.empty())
                return {};
            int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()),
                                        nullptr, 0, nullptr, nullptr);
            std::string out(static_cast<std::size_t>(n), '\0');
            WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()),
                                &out[0], n, nullptr, nullptr);
            return out;
        }

        inline bool file_exists(const std::wstring& path)
        {
            DWORD attr = GetFileAttributesW(path.c_str());
            return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY);
        }

        inline std::wstring parent_dir(const std::wstring& path)
        {
            std::size_t pos = path.find_last_of(L"\\/");
            return pos == std::wstring::npos ? std::wstring{} : path.substr(0, pos);
        }

        inline Bytes read_file(const std::wstring& path)
        {
            FILE* f = _wfopen(path.c_str(), L"rb");
            if (f == nullptr)
                throw SecretError("Cannot read " + narrow(path));
            Bytes out;
            std::uint8_t buf[4096];
            std::size_t n;
            while ((n = fread(buf, 1, sizeof(buf), f)) > 0)
                out.insert(out.end(), buf, buf + n);
            bool failed = ferror(f) != 0;
            fclose(f);
            if (failed)
                throw SecretError("Cannot read " + narrow(path));
            return out;
        }

        inline void write_file(const std::wstring& path, const Bytes& data)
        {
            std::wstring dir = parent_dir(path);
            if (!dir.empty())
                SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr);   // ok if it exists

            // Write to a temp file first so a crash never leaves half a key.
            std::wstring tmp = path + L".tmp";
            FILE* f = _wfopen(tmp.c_str(), L"wb");
            if (f == nullptr)
                throw SecretError("Cannot write " + narrow(tmp));
            bool ok = data.empty() || fwrite(data.data(), 1, data.size(), f) == data.size();
            ok = (fclose(f) == 0) && ok;
            if (!ok || !MoveFileExW(tmp.c_str(), path.c_str(),
                                    MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
                DeleteFileW(tmp.c_str());
                throw SecretError("Cannot write " + narrow(path));
            }
        }

        // Old scheme, kept only to read and migrate existing values.
        // Same as decrypt_str/encrypt_str in utils/tools.h (first 100 chars).
        inline std::string legacy_shift(std::string s, int delta)
        {
            for (std::size_t i = 0; i < s.size() && i < 100 && s[i] != '\0'; ++i)
                s[i] = static_cast<char>(s[i] + delta);
            return s;
        }
    }

    /* ------------------------------------------------------------------ */

    class KeyStore
    {
    public:
        static KeyStore& instance()
        {
            static KeyStore store;
            return store;
        }

        static std::wstring key_path()
        {
            std::wstring dir;
            const wchar_t* base = _wgetenv(L"LOCALAPPDATA");
            if (base != nullptr && *base != L'\0') {
                dir = base;
            } else {
                wchar_t tmp[MAX_PATH + 1] = {0};
                GetTempPathW(MAX_PATH, tmp);
                dir = tmp;
            }
            if (!dir.empty() && dir.back() != L'\\' && dir.back() != L'/')
                dir += L'\\';
            return dir + L"Baryonic\\ClusterManager\\cluster.key";
        }

        bool has_key()
        {
            load();
            return !m_key.empty();
        }

        // "" when there is no key on this PC.
        std::string key_id()
        {
            load();
            return m_key.empty() ? std::string{} : detail::hex(detail::sha256(m_key), 4);
        }

        const Bytes& key()
        {
            load();
            if (m_key.empty())
                throw MissingKeyError("There is no Cluster Manager key on this PC. "
                                      "Import the key from the PC where server passwords were saved.");
            return m_key;
        }

        // Creates a new key. Refuses to replace an existing one.
        void create_key()
        {
            load();
            if (!m_key.empty())
                throw SecretError("A Cluster Manager key already exists on this PC.");
            Bytes key = detail::random_bytes(kKeySize);
            detail::write_file(key_path(), detail::dpapi_protect(key));
            m_key = std::move(key);
        }

        // Passphrase-protected copy of the key for another PC.
        void export_key(const std::wstring& file, const std::string& passphrase)
        {
            if (passphrase.size() < 12)
                throw SecretError("Use a passphrase of at least 12 characters.");
            Bytes salt = detail::random_bytes(kSaltSize);
            Bytes wrap_key = detail::pbkdf2_sha256(passphrase, salt, kPbkdf2Iterations);
            Bytes sealed = detail::aes_gcm_encrypt(wrap_key, key());
            detail::wipe(wrap_key);

            Bytes out(kExportMagic, kExportMagic + sizeof(kExportMagic));
            out.insert(out.end(), salt.begin(), salt.end());
            out.insert(out.end(), sealed.begin(), sealed.end());
            detail::write_file(file, out);
        }

        // Installs a key exported from another PC. If this PC already has
        // a different key, it is replaced only when replace_existing is true.
        void import_key(const std::wstring& file, const std::string& passphrase,
                        bool replace_existing = false)
        {
            Bytes in = detail::read_file(file);
            const std::size_t header = sizeof(kExportMagic) + kSaltSize;
            if (in.size() < header + kNonceSize + kTagSize ||
                !std::equal(in.begin(), in.begin() + sizeof(kExportMagic), kExportMagic))
                throw SecretError("This is not a Cluster Manager key file.");

            Bytes salt(in.begin() + sizeof(kExportMagic), in.begin() + header);
            Bytes sealed(in.begin() + header, in.end());
            Bytes wrap_key = detail::pbkdf2_sha256(passphrase, salt, kPbkdf2Iterations);
            Bytes key;
            bool ok = detail::aes_gcm_decrypt(wrap_key, sealed, key);
            detail::wipe(wrap_key);
            if (!ok || key.size() != kKeySize)
                throw SecretError("Wrong passphrase, or the key file is damaged.");

            load();
            if (!m_key.empty() && m_key != key && !replace_existing)
                throw SecretError("This PC already has a different Cluster Manager key.");

            detail::write_file(key_path(), detail::dpapi_protect(key));
            detail::wipe(m_key);
            m_key = std::move(key);
        }

    private:
        KeyStore() = default;
        ~KeyStore() { detail::wipe(m_key); }

        void load()
        {
            if (m_loaded)
                return;
            m_loaded = true;
            if (!detail::file_exists(key_path()))
                return;
            m_key = detail::dpapi_unprotect(detail::read_file(key_path()));
            if (m_key.size() != kKeySize) {
                detail::wipe(m_key);
                m_key.clear();
                throw SecretError("The Cluster Manager key file is damaged: " + detail::narrow(key_path()));
            }
        }

        Bytes m_key;
        bool m_loaded{false};
    };

    /* ------------------------------------------------------------------ */

    inline bool is_encrypted(const std::string& stored)
    {
        return stored.rfind(kPrefix, 0) == 0 && stored.find('}') != std::string::npos;
    }

    inline bool is_legacy(const std::string& stored)
    {
        return !stored.empty() && !is_encrypted(stored);
    }

    // Plain text -> stored form. Creates the key on first use if this PC
    // has none. Empty stays empty.
    inline std::string encrypt(const std::string& plain)
    {
        if (plain.empty())
            return {};

        auto& store = KeyStore::instance();
        if (!store.has_key())
            store.create_key();

        Bytes in(plain.begin(), plain.end());
        Bytes sealed = detail::aes_gcm_encrypt(store.key(), in);
        detail::wipe(in);
        return std::string(kPrefix) + store.key_id() + "}" + detail::base64_encode(sealed);
    }

    // Stored form -> plain text. Reads both new and legacy values.
    inline std::string decrypt(const std::string& stored)
    {
        if (stored.empty())
            return {};
        if (!is_encrypted(stored))
            return detail::legacy_shift(stored, -2);

        const std::size_t close = stored.find('}');
        const std::string key_id = stored.substr(std::char_traits<char>::length(kPrefix),
                                                 close - std::char_traits<char>::length(kPrefix));
        auto& store = KeyStore::instance();
        if (!store.has_key())
            throw MissingKeyError("Server passwords are encrypted, but this PC has no Cluster Manager key. "
                                  "Import the key from the PC where they were saved.");
        if (store.key_id() != key_id)
            throw MissingKeyError("Server passwords were encrypted with another Cluster Manager key (id " +
                                  key_id + "); this PC has key " + store.key_id() + ". Import the right key.");

        Bytes sealed;
        if (!detail::base64_decode(stored.substr(close + 1), sealed))
            throw SecretError("A stored server password is damaged (bad encoding).");

        Bytes plain;
        if (!detail::aes_gcm_decrypt(store.key(), sealed, plain))
            throw SecretError("A stored server password is damaged or was changed outside Cluster Manager.");

        std::string out(plain.begin(), plain.end());
        detail::wipe(plain);
        return out;
    }
}

}

#endif // CLUSTERMAN_SECRETBOX_H
