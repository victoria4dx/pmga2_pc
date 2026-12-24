/* The Windows cryptography calls the setup and the save states use, for the Linux build (winlx_crypt.c): SHA-1, SHA-256, AES-128 CBC decryption and random bytes. */
#pragma once
#include <windows.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef void *BCRYPT_ALG_HANDLE, *BCRYPT_HASH_HANDLE, *BCRYPT_KEY_HANDLE;
#define BCRYPT_SHA1_ALGORITHM L"SHA1"
#define BCRYPT_SHA256_ALGORITHM L"SHA256"
#define BCRYPT_AES_ALGORITHM L"AES"
#define BCRYPT_CHAINING_MODE L"ChainingMode"
#define BCRYPT_CHAIN_MODE_CBC L"ChainingModeCBC"
#define BCRYPT_USE_SYSTEM_PREFERRED_RNG 2u
#define BCRYPT_SUCCESS(s) ((s) >= 0)
NTSTATUS BCryptOpenAlgorithmProvider(BCRYPT_ALG_HANDLE *a, const wchar_t *name, const wchar_t *who, ULONG flags);
NTSTATUS BCryptCloseAlgorithmProvider(BCRYPT_ALG_HANDLE a, ULONG flags);
NTSTATUS BCryptSetProperty(BCRYPT_ALG_HANDLE a, const wchar_t *name, PUCHAR v, ULONG n, ULONG flags);
NTSTATUS BCryptHash(BCRYPT_ALG_HANDLE a, PUCHAR secret, ULONG ns, PUCHAR in, ULONG n, PUCHAR out, ULONG no);
NTSTATUS BCryptCreateHash(BCRYPT_ALG_HANDLE a, BCRYPT_HASH_HANDLE *h, PUCHAR obj, ULONG no, PUCHAR secret, ULONG ns, ULONG flags);
NTSTATUS BCryptHashData(BCRYPT_HASH_HANDLE h, PUCHAR in, ULONG n, ULONG flags);
NTSTATUS BCryptFinishHash(BCRYPT_HASH_HANDLE h, PUCHAR out, ULONG n, ULONG flags);
NTSTATUS BCryptDestroyHash(BCRYPT_HASH_HANDLE h);
NTSTATUS BCryptGenerateSymmetricKey(BCRYPT_ALG_HANDLE a, BCRYPT_KEY_HANDLE *k, PUCHAR obj, ULONG no, PUCHAR key, ULONG n, ULONG flags);
NTSTATUS BCryptDecrypt(BCRYPT_KEY_HANDLE k, PUCHAR in, ULONG n, void *pad, PUCHAR iv, ULONG niv, PUCHAR out, ULONG no, ULONG *got, ULONG flags);
NTSTATUS BCryptDestroyKey(BCRYPT_KEY_HANDLE k);
NTSTATUS BCryptGenRandom(BCRYPT_ALG_HANDLE a, PUCHAR out, ULONG n, ULONG flags);
#ifdef __cplusplus
}
#endif
