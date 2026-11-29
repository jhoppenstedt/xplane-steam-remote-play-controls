#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winhttp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "command_catalog.h"

void free_catalog(CommandCatalog *catalog)
{
    for (int i = 0; i < catalog->count; ++i)
        free(catalog->names[i]);
    free(catalog->names);
    *catalog = (CommandCatalog){0};
}

static void add_name(CommandCatalog *catalog, const char *name, size_t length)
{
    if (!length || length > 1023 || !memchr(name, '/', length))
        return;
    for (size_t i = 0; i < length; ++i) {
        const unsigned char ch = (unsigned char)name[i];
        if (isspace(ch) || ch == '\\' || ch == '"')
            return;
    }
    if (catalog->count == catalog->capacity) {
        const int capacity = catalog->capacity ? 2 * catalog->capacity : 256;
        char **names = realloc(catalog->names, (size_t)capacity * sizeof *names);
        if (!names)
            return;
        catalog->names = names;
        catalog->capacity = capacity;
    }
    char *copy = malloc(length + 1);
    if (copy) {
        memcpy(copy, name, length);
        copy[length] = '\0';
        catalog->names[catalog->count++] = copy;
    }
}

/* Read JSON string tokens, skipping escaped quotes and braces in descriptions. */
static const char *string_end(const char *text)
{
    for (; *text; ++text) {
        if (*text == '"')
            return text;
        if (*text == '\\' && text[1])
            ++text;
    }
    return NULL;
}

static void parse_command_names(CommandCatalog *catalog, const char *json)
{
    const char *token = json;
    while ((token = strchr(token, '"')) != NULL) {
        const char *end = string_end(++token);
        if (!end)
            return;
        if (end - token == 4 && memcmp(token, "name", 4) == 0) {
            const char *value = end + 1;
            while (isspace((unsigned char)*value))
                ++value;
            if (*value == ':') {
                ++value;
                while (isspace((unsigned char)*value))
                    ++value;
                if (*value == '"') {
                    const char *value_end = string_end(++value);
                    if (!value_end)
                        return;
                    add_name(catalog, value, (size_t)(value_end - value));
                    end = value_end;
                }
            }
        }
        token = end + 1;
    }
}

static char *fetch_commands(unsigned short port)
{
    const size_t max_response = 16u * 1024u * 1024u;
    HINTERNET session = WinHttpOpen(L"Steam Remote Play Flight Controls",
                                    WINHTTP_ACCESS_TYPE_NO_PROXY,
                                    WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session)
        return NULL;
    WinHttpSetTimeouts(session, 500, 500, 500, 1200);
    HINTERNET connection = WinHttpConnect(session, L"127.0.0.1", port, 0);
    HINTERNET request = connection ?
        WinHttpOpenRequest(connection, L"GET", L"/api/v2/commands?fields=name",
                           NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, 0) : NULL;
    char *response = NULL;
    if (request) {
        DWORD redirect_policy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
        WinHttpSetOption(request, WINHTTP_OPTION_REDIRECT_POLICY, &redirect_policy,
                         sizeof redirect_policy);
        DWORD status = 0, status_size = sizeof status;
        if (WinHttpSendRequest(request, L"Accept: application/json\r\n", (DWORD)-1,
                               WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
            WinHttpReceiveResponse(request, NULL) &&
            WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                               WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_size,
                               WINHTTP_NO_HEADER_INDEX) && status == 200) {
            char chunk[16384];
            size_t used = 0, capacity = 0;
            const ULONGLONG deadline = GetTickCount64() + 4000;
            while (GetTickCount64() < deadline) {
                DWORD bytes = 0;
                if (!WinHttpReadData(request, chunk, sizeof chunk, &bytes) ||
                    used + bytes > max_response)
                    break;
                if (!bytes) {
                    if (response)
                        response[used] = '\0';
                    goto close_handles;
                }
                if (used + bytes + 1 > capacity) {
                    const size_t needed = used + bytes + 1;
                    capacity = capacity * 2 > needed ? capacity * 2 : needed;
                    char *larger = realloc(response, capacity);
                    if (!larger)
                        break;
                    response = larger;
                }
                memcpy(response + used, chunk, bytes);
                used += bytes;
            }
            free(response);
            response = NULL;
        }
    }
close_handles:
    if (request)
        WinHttpCloseHandle(request);
    if (connection)
        WinHttpCloseHandle(connection);
    WinHttpCloseHandle(session);
    return response;
}

static int compare_names(const void *a, const void *b)
{
    return _stricmp(*(char *const *)a, *(char *const *)b);
}

void load_catalog(CommandCatalog *catalog, const char *commands_file, unsigned short port)
{
    char *json = fetch_commands(port);
    if (json) {
        parse_command_names(catalog, json);
        free(json);
        catalog->live = catalog->count > 0;
    }
    if (!catalog->live) {
        FILE *file = fopen(commands_file, "r");
        if (file) {
            char line[4096];
            while (fgets(line, sizeof line, file)) {
                char *start = line;
                while (isspace((unsigned char)*start))
                    ++start;
                if (*start && *start != '#')
                    add_name(catalog, start, strcspn(start, " \t\r\n"));
            }
            fclose(file);
        }
    }
    if (catalog->count > 1)
        qsort(catalog->names, (size_t)catalog->count, sizeof *catalog->names, compare_names);
}
