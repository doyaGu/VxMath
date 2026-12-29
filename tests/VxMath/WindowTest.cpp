#include "XBuffer.h"
#include "XText.h"
#include "gtest/gtest.h"
#include "VxMath.h"
#include "TemporaryDirectory.h"

#include <stdio.h>
#ifndef _WIN32
#include <sys/stat.h>
#endif

static const size_t kLegacyWindowsPathLimit = 260;

class VxWindowFunctionsTest : public ::testing::Test {
protected:
    void SetUp() override {
        m_originalDir = VxGetCurrentDirectory();
        ASSERT_TRUE(m_directory.IsValid());
        m_tempDir = m_directory.Path();
    }

    void TearDown() override {
        if (!m_originalDir.IsEmpty())
            VxSetCurrentDirectory(m_originalDir.CStr());
        if (!m_tempDir.IsEmpty())
            EXPECT_TRUE(VxDeleteDirectory(m_tempDir.CStr()));
    }

    static void WriteTestFile(const XText &path) {
        FILE *file = fopen(path.CStr(), "wb");
        ASSERT_TRUE(file != NULL);
        EXPECT_EQ(7u, fwrite("content", 1, 7, file));
        EXPECT_EQ(0, fclose(file));
    }

    static void LinkTestDirectory(const XText &target, const XText &link) {
#ifdef _WIN32
        DWORD flags = SYMBOLIC_LINK_FLAG_DIRECTORY;
#ifdef SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE
        flags |= SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE;
#endif
        ASSERT_TRUE(CreateSymbolicLinkA(link.CStr(), target.CStr(), flags)) << GetLastError();
#else
        ASSERT_EQ(0, symlink(target.CStr(), link.CStr()));
#endif
    }

    TemporaryDirectory m_directory;
    XText m_tempDir;
    XString m_originalDir;
};

// --- Keyboard and Input Tests ---

TEST_F(VxWindowFunctionsTest, ScanCodeToAscii) {
    // Test without shift key
    unsigned char keyState[256] = {0};
    XDWORD scanCodeA = 0x1E; // CKKEY_A / DirectInput-style A
    EXPECT_EQ(VxScanCodeToAscii(scanCodeA, keyState), 'a');

    keyState[0x2A] = 0x80; // CKKEY_LSHIFT
    EXPECT_EQ(VxScanCodeToAscii(scanCodeA, keyState), 'A');

    keyState[0x2A] = 0;
    keyState[0x3A] = 0x01; // CKKEY_CAPITAL toggle bit
    EXPECT_EQ(VxScanCodeToAscii(scanCodeA, keyState), 'A');

    keyState[0x2A] = 0x80;
    EXPECT_EQ(VxScanCodeToAscii(scanCodeA, keyState), 'a');

    keyState[0x3A] = 0;
    EXPECT_EQ(VxScanCodeToAscii(0x02, keyState), '!');

    // Test a non-printable key
    keyState[0x2A] = 0;
    XDWORD scanCodeF1 = 0x3B; // CKKEY_F1 / DirectInput-style F1
    EXPECT_EQ(VxScanCodeToAscii(scanCodeF1, keyState), 0);
}

TEST_F(VxWindowFunctionsTest, ScanCodeToName) {
    char keyName[256];
    // This is highly layout-dependent, but we can test special keys
    XDWORD scanCodeLeft = 0xCB; // CKKEY_LEFT / DirectInput-style Left
    EXPECT_GT(VxScanCodeToName(scanCodeLeft, keyName), 0);
    EXPECT_STREQ(keyName, "Left Arrow");

    EXPECT_GT(VxScanCodeToName(0xC9, keyName), 0);
    EXPECT_STREQ(keyName, "PREVIOUS");

    EXPECT_GT(VxScanCodeToName(0xD1, keyName), 0);
    EXPECT_STREQ(keyName, "NEXT");

    EXPECT_GT(VxScanCodeToName(0x4A, keyName), 0);
    EXPECT_STREQ(keyName, "Numpad -");

    EXPECT_GT(VxScanCodeToName(0x4E, keyName), 0);
    EXPECT_STREQ(keyName, "Numpad +");
}

// --- Cursor Management Tests ---

TEST_F(VxWindowFunctionsTest, CursorFunctions) {
    // These functions' effects are visual and hard to automate a check for.
    // The test ensures they can be called without crashing.
    EXPECT_NO_THROW(VxShowCursor(FALSE));
    EXPECT_NO_THROW(VxShowCursor(TRUE));

    EXPECT_TRUE(VxSetCursor(VXCURSOR_NORMALSELECT));
    EXPECT_TRUE(VxSetCursor(VXCURSOR_BUSY));
    EXPECT_TRUE(VxSetCursor(VXCURSOR_MOVE));
    EXPECT_TRUE(VxSetCursor(VXCURSOR_LINKSELECT));
}

// --- FPU Control Word Tests ---
TEST_F(VxWindowFunctionsTest, FPUControlWord) {
    // Get the initial FPU control word
    XWORD initialFpu = VxGetFPUControlWord();

    // Set it to a known state (e.g., the base state) and then back
    EXPECT_NO_THROW(VxSetBaseFPUControlWord());
    XWORD baseFpu = VxGetFPUControlWord();
    EXPECT_NE(baseFpu, 0); // Should not be zero

    // Restore the initial state
    EXPECT_NO_THROW(VxSetFPUControlWord(initialFpu));
    EXPECT_EQ(VxGetFPUControlWord(), initialFpu);
}

// --- Filesystem and Path Tests ---

TEST_F(VxWindowFunctionsTest, FilesystemOperations) {
    const XString temp = VxGetTempPath();
    EXPECT_TRUE(VxDirectoryExists(temp.CStr()));
    const XText dir = m_tempDir + "/NewDirectory";
    ASSERT_TRUE(VxMakeDirectory(dir.CStr()));
    EXPECT_TRUE(VxDirectoryExists(dir.CStr()));
    EXPECT_TRUE(VxRemoveDirectory(dir.CStr()));
    EXPECT_FALSE(VxDirectoryExists(dir.CStr()));

    const XText parent = m_tempDir + "/Parent";
    const XText child = parent + "/child.txt";
    ASSERT_TRUE(VxMakeDirectory(parent.CStr()));
    WriteTestFile(child);
    ASSERT_TRUE(VxFileExists(child.CStr()));
    EXPECT_TRUE(VxDeleteDirectory(parent.CStr()));
    EXPECT_FALSE(VxDirectoryExists(parent.CStr()));

    const XText tree = m_tempDir + "/a/b";
    EXPECT_TRUE(VxCreateFileTree((tree + "/c.txt").CStr()));
    EXPECT_TRUE(VxDirectoryExists(tree.CStr()));
}

TEST_F(VxWindowFunctionsTest, DeleteDirectoryRemovesTheWholeTree) {
    const XText root = m_tempDir + "/Tree";
    ASSERT_TRUE(VxMakeDirectory((root + "/a/b").CStr()));
    ASSERT_TRUE(VxMakeDirectory((root + "/empty").CStr()));
    WriteTestFile(root + "/file.txt");
    const XText path = root + "/a/b/read-only.txt";
    WriteTestFile(path);
#ifdef _WIN32
    ASSERT_TRUE(SetFileAttributesA(path.CStr(), FILE_ATTRIBUTE_READONLY));
#else
    ASSERT_EQ(0, chmod(path.CStr(), S_IRUSR));
#endif
    EXPECT_TRUE(VxDeleteDirectory(root.CStr()));
    EXPECT_FALSE(VxDirectoryExists(root.CStr()));
}

TEST_F(VxWindowFunctionsTest, DeleteDirectoryHandlesLongRootsAndDescendants) {
    const XText root = m_tempDir + "/Tree";
    XText deep = root;
    while (deep.Size() < kLegacyWindowsPathLimit + 64)
        deep += "/long-directory-component";
#ifdef _WIN32
    XText native = XText("\\\\?\\") + deep;
    for (size_t i = 0; i < native.Size(); ++i)
        if (native[i] == '/') native[i] = '\\';
#else
    const XText &native = deep;
#endif
    ASSERT_TRUE(VxMakeDirectory(native.CStr()));
    ASSERT_TRUE(VxDirectoryExists(native.CStr()));
    EXPECT_TRUE(VxDeleteDirectory(deep.CStr()));
    EXPECT_FALSE(VxDirectoryExists(native.CStr()));
#ifdef _WIN32
    ASSERT_TRUE(VxMakeDirectory(native.CStr()));
    EXPECT_TRUE(VxDeleteDirectory(native.CStr()));
    EXPECT_FALSE(VxDirectoryExists(native.CStr()));
#endif
    ASSERT_TRUE(VxMakeDirectory(native.CStr()));
#ifdef _WIN32
    WriteTestFile(native + "\\payload.txt");
#else
    WriteTestFile(native + "/payload.txt");
#endif
    EXPECT_TRUE(VxDeleteDirectory(root.CStr()));
    EXPECT_FALSE(VxDirectoryExists(root.CStr()));
}

TEST_F(VxWindowFunctionsTest, DeleteDirectoryRejectsFilesAndInvalidPaths) {
    const XText file = m_tempDir + "/file.txt";
    WriteTestFile(file);
    EXPECT_FALSE(VxDeleteDirectory(file.CStr()));
    EXPECT_TRUE(VxFileExists(file.CStr()));
    EXPECT_FALSE(VxDeleteDirectory((m_tempDir + "/missing").CStr()));
    EXPECT_FALSE(VxDeleteDirectory(""));
    EXPECT_FALSE(VxDeleteDirectory(NULL));
    EXPECT_FALSE(VxDeleteDirectory((m_tempDir + "/*.txt").CStr()));
    EXPECT_FALSE(VxDeleteDirectory((m_tempDir + "/.").CStr()));
    EXPECT_TRUE(VxFileExists(file.CStr()));
}

TEST_F(VxWindowFunctionsTest, DeleteDirectoryDoesNotFollowLinks) {
    const XText kept = m_tempDir + "/Kept";
    const XText tree = m_tempDir + "/Tree";
    const XText file = kept + "/file.txt";
    ASSERT_TRUE(VxMakeDirectory(kept.CStr()));
    ASSERT_TRUE(VxMakeDirectory(tree.CStr()));
    WriteTestFile(file);
    const XText link = tree + "/link";
    LinkTestDirectory(kept, link);
    LinkTestDirectory(m_tempDir + "/Missing", tree + "/dangling");
    EXPECT_FALSE(VxDeleteDirectory(link.CStr()));
    EXPECT_FALSE(VxDeleteDirectory((link + '/').CStr()));
    ASSERT_TRUE(VxFileExists(file.CStr()));
    EXPECT_TRUE(VxDeleteDirectory(tree.CStr()));
    EXPECT_FALSE(VxDirectoryExists(tree.CStr()));
    EXPECT_TRUE(VxFileExists(file.CStr()));
}

TEST_F(VxWindowFunctionsTest, CreateFileTreeFailsWhenIntermediateComponentIsAFile) {
    const XText blocker = m_tempDir + "/blocker";
    WriteTestFile(blocker);
    EXPECT_FALSE(VxCreateFileTree((blocker + "/child/leaf.txt").CStr()));
    EXPECT_TRUE(VxFileExists(blocker.CStr()));
    EXPECT_FALSE(VxDirectoryExists((blocker + "/child").CStr()));
}

TEST_F(VxWindowFunctionsTest, CreateFileTreeRejectsEmptyInput) {
    EXPECT_FALSE(VxCreateFileTree(NULL));
    EXPECT_FALSE(VxCreateFileTree(""));
}

#ifdef _WIN32
TEST_F(VxWindowFunctionsTest, CreateFileTreeAcceptsRootRelativePath) {
    ASSERT_TRUE(VxSetCurrentDirectory(m_tempDir.CStr()));
    const XText parent = m_tempDir + "/root-relative/child";
    ASSERT_GE(parent.Size(), 3u);
    ASSERT_EQ(':', parent[1]);
    EXPECT_TRUE(VxCreateFileTree((parent.Substring(2) + "/leaf.txt").CStr()));
    EXPECT_TRUE(VxDirectoryExists(parent.CStr()));
}
#endif

TEST_F(VxWindowFunctionsTest, CurrentDirectory) {
    ASSERT_FALSE(m_originalDir.IsEmpty());
    WriteTestFile(m_tempDir + "/marker.txt");
    ASSERT_TRUE(VxSetCurrentDirectory(m_tempDir.CStr()));
    XBuffer<char> path(4096, '\0');
    ASSERT_TRUE(VxGetCurrentDirectory(path.Data(), path.Size()));
    EXPECT_TRUE(VxFileExists((XText(path.Data()) + "/marker.txt").CStr()));
}

#ifndef _WIN32
TEST_F(VxWindowFunctionsTest, CurrentDirectoryAcceptsWindowsSeparators) {
    const XText child = m_tempDir + "/3D Entities/Level";
    ASSERT_TRUE(VxMakeDirectory(child.CStr()));
    XText windowsPath = child;
    for (size_t i = 0; i < windowsPath.Size(); ++i)
        if (windowsPath[i] == '/') windowsPath[i] = '\\';
    ASSERT_TRUE(VxSetCurrentDirectory(windowsPath.CStr()));
    struct stat expected, current;
    ASSERT_EQ(0, stat(child.CStr(), &expected));
    ASSERT_EQ(0, stat(".", &current));
    EXPECT_EQ(expected.st_dev, current.st_dev);
    EXPECT_EQ(expected.st_ino, current.st_ino);
}
#endif

TEST_F(VxWindowFunctionsTest, MakePath) {
    char path[64];
#ifdef _WIN32
    ASSERT_TRUE(VxMakePath(path, sizeof(path), "C:\\Temp", "test.txt"));
    EXPECT_STREQ("C:\\Temp\\test.txt", path);
#else
    ASSERT_TRUE(VxMakePath(path, sizeof(path), "/tmp", "test.txt"));
    EXPECT_STREQ("/tmp/test.txt", path);
#endif
}

TEST_F(VxWindowFunctionsTest, MakePathAcceptsExplicitLongBuffer) {
    XText longDirectory(kLegacyWindowsPathLimit + 16, 'a');
    const char *file = "test.txt";
    const size_t bufferSize = longDirectory.Size() + strlen(file) + 2;
    XBuffer<char> fullPath(bufferSize, '\0');

    EXPECT_TRUE(VxMakePath(fullPath.Data(), fullPath.Size(), longDirectory.CStr(), file));
    EXPECT_GT(strlen(fullPath.Data()), kLegacyWindowsPathLimit);
}

TEST_F(VxWindowFunctionsTest, MakePathWritesXString) {
    XString path;
#ifdef _WIN32
    ASSERT_TRUE(VxMakePath(path, "C:\\Temp", "test.txt"));
    EXPECT_STREQ("C:\\Temp\\test.txt", path.CStr());
#else
    ASSERT_TRUE(VxMakePath(path, "/tmp", "test.txt"));
    EXPECT_STREQ("/tmp/test.txt", path.CStr());
#endif
}

TEST_F(VxWindowFunctionsTest, TestDiskSpace) {
    // Check for a small amount of space (should always be available)
    EXPECT_TRUE(VxTestDiskSpace(m_tempDir.CStr(), 1024)); // 1 KB

    // Check for an impossibly large amount of space (should fail)
    // Using ULONG_MAX which is guaranteed to be larger than available disk space.
    // EXPECT_FALSE(VxTestDiskSpace(m_tempDir.CStr(), ULONG_MAX));
}

// --- Environment and Module Tests ---

TEST_F(VxWindowFunctionsTest, EnvironmentVariable) {
    const char *varName = "VX_MATH_TEST_VAR";
    const char *varValue = "HelloWorld123";
    XString readValue;

    // Test setting a variable
    ASSERT_TRUE(VxSetEnvironmentVariable(varName, varValue));

    // Test getting the variable
    ASSERT_TRUE(VxGetEnvironmentVariable(varName, readValue));
    EXPECT_STREQ(readValue.CStr(), varValue);

    // Clean up by unsetting the variable
    ASSERT_TRUE(VxSetEnvironmentVariable(varName, nullptr));
    EXPECT_FALSE(VxGetEnvironmentVariable(varName, readValue));
}

TEST_F(VxWindowFunctionsTest, UrlEscaping) {
    XString escapedUrl;
    const char *originalUrl = "http://example.com/a path?q=a&b=c";
    const char *expectedEscaped = "http://example.com/a%20path?q%3da%26b%3dc";

    VxEscapeURL(originalUrl, escapedUrl);
    EXPECT_STREQ(escapedUrl.CStr(), expectedEscaped);

    VxUnEscapeUrl(escapedUrl);
    EXPECT_STREQ(escapedUrl.CStr(), originalUrl);
}

TEST_F(VxWindowFunctionsTest, ModuleFunctions) {
    const XString executable = VxGetModuleFileName(nullptr);
    ASSERT_FALSE(executable.IsEmpty());
    ASSERT_TRUE(VxSetCurrentDirectory(m_tempDir.CStr()));

    INSTANCE_HANDLE hMod = VxGetModuleHandle(nullptr);
    ASSERT_NE(hMod, nullptr);

    XString modulePath = VxGetModuleFileName(hMod);
    ASSERT_FALSE(modulePath.IsEmpty());
    EXPECT_STREQ(executable.CStr(), modulePath.CStr());

    XBuffer<char> moduleBuffer((size_t)modulePath.Length() + 1u, '\0');
    size_t pathLen = VxGetModuleFileName(hMod, moduleBuffer.Data(), moduleBuffer.Size());
    ASSERT_EQ((size_t)modulePath.Length(), pathLen);
    EXPECT_STREQ(moduleBuffer.Data(), modulePath.CStr());
    EXPECT_TRUE(VxFileExists(modulePath.CStr())) << modulePath.CStr();
}

#ifdef _WIN32
TEST_F(VxWindowFunctionsTest, FontLifecycleAndInfo) {
    FONT_HANDLE font = VxCreateFont("Arial", 16, 700, TRUE, TRUE);
    ASSERT_NE(font, nullptr);

    VXFONTINFO info;
    EXPECT_TRUE(VxGetFontInfo(font, info));
    EXPECT_FALSE(info.FaceName.IsEmpty());
    EXPECT_GT(info.Height, 0);
    EXPECT_EQ(info.Weight, 700);
    EXPECT_TRUE(info.Italic);
    EXPECT_TRUE(info.Underline);
    VxDeleteFont(font);
}

TEST_F(VxWindowFunctionsTest, DrawBitmapTextWritesPixelsBackToImage) {
    VxImageDescEx desc;
    desc.Width = 160;
    desc.Height = 40;
    desc.BitsPerPixel = 32;
    desc.BytesPerLine = desc.Width * 4;
    VxBppToMask(desc);
    XBuffer<XDWORD> pixels((size_t)desc.Width * (size_t)desc.Height, 0);
    desc.Image = reinterpret_cast<XBYTE *>(pixels.Data());

    BITMAP_HANDLE bitmap = VxCreateBitmap(desc);
    FONT_HANDLE font = VxCreateFont("Arial", 18, 700, FALSE, FALSE);
    ASSERT_NE(bitmap, nullptr);
    ASSERT_NE(font, nullptr);

    CKRECT rect = {0, 0, desc.Width, desc.Height};
    EXPECT_TRUE(VxDrawBitmapText(bitmap, font, "NeMo2", &rect,
                                 VXTEXT_LEFT | VXTEXT_VCENTER, 0x00000000, 0xFFFFFFFF));
    EXPECT_TRUE(VxCopyBitmap(bitmap, desc));

    size_t coloredPixels = 0;
    for (size_t i = 0; i < pixels.Size(); ++i) {
        if ((pixels[i] & 0x00FFFFFFu) != 0)
            ++coloredPixels;
    }
    EXPECT_GT(coloredPixels, 0u);

    VxDeleteFont(font);
    VxDeleteBitmap(bitmap);
}
#endif
