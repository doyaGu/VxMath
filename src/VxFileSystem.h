#ifndef VXFILESYSTEM_H
#define VXFILESYSTEM_H

#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_iostream.h>
#ifdef __ANDROID__
#include <SDL3/SDL_system.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include "XString.h"

// SDL falls back to the Java asset manager even for missing absolute paths.
static inline bool VxAndroidHasJVM() {
    // The VM may become available after the first native file access.
    return SDL_GetAndroidJNIEnv() != NULL;
}

static inline Sint64 SDLCALL VxAndroidFileSize(void *data) {
    struct stat info;
    return fstat(fileno((FILE *) data), &info) == 0 && S_ISREG(info.st_mode) ? info.st_size : -1;
}

static inline size_t SDLCALL VxAndroidFileRead(void *data, void *buffer, size_t size, SDL_IOStatus *status) {
    FILE *file = (FILE *) data;
    const size_t count = fread(buffer, 1, size, file);
    if (count < size)
        *status = ferror(file) ? SDL_IO_STATUS_ERROR : SDL_IO_STATUS_EOF;
    return count;
}

static inline bool SDLCALL VxAndroidFileClose(void *data) {
    return fclose((FILE *) data) == 0;
}
#endif

static inline SDL_IOStream *VxOpenReadStream(const char *path) {
#ifdef __ANDROID__
    if (!VxAndroidHasJVM()) {
        FILE *file = fopen(path, "rb");
        if (!file)
            return NULL;
        // fopen accepts directories on Android. Match SDL_IOFromFile's open error.
        if (VxAndroidFileSize(file) < 0) {
            fclose(file);
            return NULL;
        }
        SDL_IOStreamInterface io;
        SDL_INIT_INTERFACE(&io);
        io.size = VxAndroidFileSize;
        io.read = VxAndroidFileRead;
        io.close = VxAndroidFileClose;
        SDL_IOStream *stream = SDL_OpenIO(&io, file);
        if (!stream)
            fclose(file);
        return stream;
    }
#endif
    return SDL_IOFromFile(path, "rb");
}

static inline SDL_PathType VxPathType(const char *path) {
#ifdef __ANDROID__
    if (!VxAndroidHasJVM()) {
        struct stat info;
        if (stat(path, &info) != 0)
            return SDL_PATHTYPE_NONE;
        if (S_ISDIR(info.st_mode))
            return SDL_PATHTYPE_DIRECTORY;
        return S_ISREG(info.st_mode) ? SDL_PATHTYPE_FILE : SDL_PATHTYPE_OTHER;
    }
#endif
    SDL_PathInfo info;
    return SDL_GetPathInfo(path, &info) ? info.type : SDL_PATHTYPE_NONE;
}

static inline bool VxEnumerateDirectory(const char *path, SDL_EnumerateDirectoryCallback callback, void *data) {
#ifdef __ANDROID__
    if (!VxAndroidHasJVM()) {
        if (!*path || strlen(path) >= XString::MAX_LENGTH)
            return false;
        XString prefix(path);
        if (prefix.Length() && prefix[prefix.Length() - 1] != '/')
            prefix << '/';
        DIR *dir = opendir(path);
        if (!dir)
            return false;
        SDL_EnumerationResult result = SDL_ENUM_CONTINUE;
        while (result == SDL_ENUM_CONTINUE) {
            errno = 0;
            const dirent *entry = readdir(dir);
            if (!entry) {
                if (errno)
                    result = SDL_ENUM_FAILURE;
                break;
            }
            if (strcmp(entry->d_name, ".") && strcmp(entry->d_name, ".."))
                result = callback(data, prefix.CStr(), entry->d_name);
        }
        closedir(dir);
        return result != SDL_ENUM_FAILURE;
    }
#endif
    return SDL_EnumerateDirectory(path, callback, data);
}

#endif // VXFILESYSTEM_H
