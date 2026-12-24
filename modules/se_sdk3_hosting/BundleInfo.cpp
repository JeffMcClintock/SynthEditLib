#include <algorithm>
#include <fstream>
#include <iostream>
#include <string>
#include "se_filesystem.h"
#include "tinyXml2/tinyxml2.h"
#include "BundleInfo.h"
#include "xp_dynamic_linking.h"
#include "unicode_conversion.h"
#include "xplatform.h"
#include "it_enum_list.h"
#include "xp_dynamic_linking.h"
#include "GmpiSdkCommon.h"

#if defined( _WIN32 )
#undef  WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#undef  NOMINMAX
#define NOMINMAX
#include <Windows.h>
#include "Shlobj.h"
#endif

using namespace JmUnicodeConversions;

#if (GMPI_IS_PLATFORM_JUCE==1)
extern const char* se2juce_getNamedResource(const char* name, int& returnBytes);
// extern const char* se2juce_getIndexedResource(int index, int& returnBytes);
#endif

// Deliberately OUTSIDE the #if __APPLE__ block below. getPluginPath() and
// getBundleContentsFolder() are compiled on EVERY platform and both call
// this; when it lived inside the Apple guard, macOS compiled and Linux and
// Windows failed with "bundleRootOf was not declared in this scope".
// It is portable - se_fs::path and strlen only.
// inspired by: public.sdk/source/vst/vstguieditor.cpp
//void* gBundleRef = 0;
//static int openCount = 0;
//CFBundleRef getBundleRef(){return (CFBundleRef) gBundleRef;};
//------------------------------------------------------------------------
// The bundle CONTAINING a given executable, identified by directory name rather
// than by looking for a "Contents" component.
//
// "Contents" fails for two independent reasons:
//
//   NESTED bundles - an AUv3 lives at
//       <host>.app/Contents/PlugIns/<plugin>.appex/Contents/MacOS/<exe>
//   which has TWO, so taking the first returns the HOST APP. Its Resources do not
//   exist, so every lookup missed and the AUv3 loaded completely empty - no pins,
//   no prefabs, no MIDI jacks - while auval still passed it (BACKLOG M5, M7).
//
//   iOS has NONE. The layout is flat,
//       <host>.app/PlugIns/<plugin>.appex/<exe>
//   with the payload directly in the bundle root, so any rule phrased in terms of
//   "Contents" cannot work there at all.
//
// The DEEPEST ancestor carrying a bundle suffix answers both: it picks the .appex
// over its enclosing .app, and needs no "Contents" to exist. Checked against every
// artifact this project builds - standalone, .gmpi, .vst3, the macOS appex and its
// host app, and the iOS appex and its host app.
//
// ANCESTORS ONLY - the executable's own filename is not a candidate. It reads like
// a detail and is not: an exported plugin's binary is named after the bundle, WITH
// the extension, on both platforms this matters on -
//     <name>.vst3/Contents/MacOS/<name>.vst3        (SynthEdit's macOS export)
//     <name>.vst3/Contents/x86_64-win/<name>.vst3   (every Windows VST3)
// so a rule that considered the leaf picked the Mach-O/DLL as the bundle. CFBundle
// over a Mach-O has no Resources, so getResource() returned nothing, the exported
// plugin's VST3 class ids came back zeroed (countClasses() reports 2 either way),
// and the VST3 wrapper registered wvVST3WRAP:0000... - the module then went
// missing from any project using it, with no error anywhere. Found by the mac
// export test, run 33016817363.
static se_fs::path bundleRootOf(const se_fs::path& executablePath)
{
	static const char* const bundleSuffixes[] =
		{ ".appex", ".app", ".vst3", ".component", ".gmpi", ".clap", ".bundle", ".framework" };

	const se_fs::path containingFolders = executablePath.parent_path();

	se_fs::path prefix;
	se_fs::path bundleRoot;
	for (const auto& component : containingFolders)
	{
		prefix /= component;

		const auto name = component.string();
		for (const auto* suffix : bundleSuffixes)
		{
			const auto n = strlen(suffix);
			if (name.size() > n && name.compare(name.size() - n, n, suffix) == 0)
			{
				bundleRoot = prefix; // deepest wins - keep looking
				break;
			}
		}
	}
	return bundleRoot;
}

#if __APPLE__
#include <dlfcn.h>
#include <CoreFoundation/CoreFoundation.h>
#include <pwd.h>
#include <sysdir.h>  // for sysdir_start_search_path_enumeration
#include <glob.h>    // for glob needed to expand ~ to user dir

std::string expandTilde(const char* str) {
    if (!str) return {};

    glob_t globbuf;
    if (glob(str, GLOB_TILDE, nullptr, &globbuf) == 0) {
        std::string result(globbuf.gl_pathv[0]);
        globfree(&globbuf);
        return result;
    } else {
        return {};
    }
}

// ~/Library/Application Support/
std::string settingsPath() {
    char path[PATH_MAX];
    auto state = sysdir_start_search_path_enumeration(SYSDIR_DIRECTORY_APPLICATION_SUPPORT,
                                                      SYSDIR_DOMAIN_MASK_USER);
    if ((state = sysdir_get_next_search_path_enumeration(state, path))) {
        return expandTilde(path);
    } else {
        return {};
    }
}

CFBundleRef CreatePluginBundleRef()
{
	Dl_info info;
	if (!dladdr((const void*)CreatePluginBundleRef, &info) || !info.dli_fname)
		return {};

	const se_fs::path path(info.dli_fname);
	const se_fs::path bundleRoot = bundleRootOf(path);

	if (bundleRoot.empty())
		return {}; // not inside a bundle at all

	auto bundleStr = bundleRoot.string();
	CFURLRef bundleUrl = CFURLCreateFromFileSystemRepresentation(0, (const UInt8*)bundleStr.c_str(), bundleStr.length(), true);
	if (!bundleUrl)
		return {};

	CFBundleRef rBundleRef = CFBundleCreate(0, bundleUrl);
	CFRelease(bundleUrl);
	return rBundleRef;
}

void ReleasePluginBundleRef (CFBundleRef bundleRef)
{
	CFRelease (bundleRef);
}


/*
//------------------------------------------------------------------------
void ReleaseVSTGUIBundleRef ()
{
	openCount--;
	if (gBundleRef)
		CFRelease (gBundleRef);
	if (openCount == 0)
		gBundleRef = 0;
}
 */
/*
CFBundleRef BundleInfo::GetBundle()
{
    return CreatePluginBundleRef();
}
*/
#endif

#if defined(__linux__)
#include <pwd.h>
#include <unistd.h>
#include <cstdlib>

// The Linux analog of "~/Library/Application Support": $XDG_DATA_HOME, defaulting to ~/.local/share
std::string settingsPath()
{
    if (const char* xdg = getenv("XDG_DATA_HOME"); xdg && *xdg)
        return xdg;

    std::string home;
    if (const char* h = getenv("HOME"); h && *h)
        home = h;
    else if (const struct passwd* pwd = getpwuid(getuid()))
        home = pwd->pw_dir;

    return home + "/.local/share";
}
#endif

BundleInfo* BundleInfo::instance()
{
    static BundleInfo singleton;
    return &singleton;
}

BundleInfo::BundleInfo()
{
    initPluginInfo();
}

std::string getPlatformPluginsFolder()
{
#ifdef _WIN32
    char path[MAX_PATH];
    SHGetFolderPathA(nullptr, CSIDL_PROGRAM_FILES_COMMON, nullptr, SHGFP_TYPE_CURRENT, path);
    return path;
#elif defined(__APPLE__)
    return "/Library/Audio/Plug-Ins/";
#else
    // Linux has no shared plugin root common to all formats; keep everything under the per-user data dir.
    return settingsPath();
#endif
}

// The USER-domain twin of getPlatformPluginsFolder(). VST3 and AU both search
// user AND system domains; SynthEdit searched only system, so every locally
// built module -- which is exactly where a developer build belongs -- installed
// somewhere nothing read. S35.
std::string getUserPluginsFolder()
{
#ifdef _WIN32
    // No per-user equivalent of Common Files for plug-ins on Windows; the
    // system domain is the only convention, so there is no second place to look.
    return {};
#elif defined(__APPLE__)
    char path[PATH_MAX];
    auto state = sysdir_start_search_path_enumeration(SYSDIR_DIRECTORY_LIBRARY,
        SYSDIR_DOMAIN_MASK_USER);
    if ((state = sysdir_get_next_search_path_enumeration(state, path)))
    {
        return expandTilde(path) + "/Audio/Plug-Ins/";
    }
    return {};
#else
    // Linux keeps everything under the per-user data dir already, so the system
    // domain IS the user domain and a second scan would be the same folder.
    return {};
#endif
}

std::string getSettingsFolder()
{
#ifdef _WIN32
    char path[MAX_PATH];
    SHGetFolderPathA(nullptr, CSIDL_COMMON_APPDATA, nullptr, SHGFP_TYPE_CURRENT, path);
    return path;
#elif defined(__APPLE__)
    // ~/Library/Application Support/
    char path[PATH_MAX];
    auto state = sysdir_start_search_path_enumeration(SYSDIR_DIRECTORY_APPLICATION_SUPPORT,
        SYSDIR_DOMAIN_MASK_USER);
    if ((state = sysdir_get_next_search_path_enumeration(state, path))) {
        return expandTilde(path);
    }
    else {
        return {};
    }
#else
    return settingsPath();
#endif
}

se_fs::path BundleInfo::getPluginPath()
{
    se_fs::path path(gmpi_dynamic_linking::MP_GetDllFilename()); // full path of executable (might be in a bundle)

    // Was: walk to the FIRST "Contents". For a nested appex that returned the
    // enclosing HOST APP, and on iOS (no "Contents" at all) it returned the whole
    // path including the executable. bundleRootOf answers both cases.
    if (auto bundleRoot = bundleRootOf(path); !bundleRoot.empty())
        return bundleRoot;

    return path.parent_path(); // not in a bundle (Windows, bare executable)
}

se_fs::path BundleInfo::getBundleContentsFolder()
{
    se_fs::path path(gmpi_dynamic_linking::MP_GetDllFilename());

    // macOS keeps bundle payload under <bundle>/Contents; iOS is flat and has no
    // such folder, so fall back to the bundle root there. Using bundleRootOf also
    // makes a NESTED appex resolve to itself rather than to its host app.
    if (auto bundleRoot = bundleRootOf(path); !bundleRoot.empty())
    {
        std::error_code ec;
        if (auto contents = bundleRoot / "Contents"; se_fs::is_directory(contents, ec))
            return contents;

        return bundleRoot; // iOS: payload sits in the bundle root
    }

    // not in a bundle, return the folder of the windows app.
    return path.parent_path();
}

std::wstring BundleInfo::getSemFolder()
{
#if defined( _WIN32 )

    if (pluginIsBundle)
    {
        const auto path = gmpi_dynamic_linking::MP_GetDllFilename();
		assert(path.rfind(L"Contents") != std::string::npos); // if this fails, we might not be running in a bundle, or the bundle structure is wrong.
        return path.substr(0, path.rfind(L"Contents")) + L"Contents/Plugins/";
    }

    if(semFolder.empty())
        return getImbeddedFileFolder();
#else

#if 0 // ???
    if(CFBundleRef br = CreatePluginBundleRef();br)
	{
        std::string result;
        CFURLRef url2 = CFBundleCopyBuiltInPlugInsURL (br);
        char filePath2[PATH_MAX] = "";
        if (url2)
        {
            if (CFURLGetFileSystemRepresentation (url2, true, (UInt8*)filePath2, PATH_MAX))
            {
                result = filePath2;
            }
            CFRelease(url2);
        }
        ReleasePluginBundleRef(br);
        
        return Utf8ToWstring(result.c_str());
    }
#endif
#endif
    return semFolder; // ref SynthEditApp::InitInstance()
}

std::wstring BundleInfo::getResourceFolder()
{
#if (GMPI_IS_PLATFORM_JUCE==1)
    return {}; // probly should be: Utf8ToWstring(resourceTypeScheme); then we could kill all the special-case stuff mayby
    // TODO should be a subclass or something, shouldn't even be looking for a folder
#endif

#if defined( _WIN32 )
    if (pluginIsBundle)
    {
        // loading resource from bundle resource folder.
        const auto path = gmpi_dynamic_linking::MP_GetDllFilename();
        return path.substr(0, path.find(L"Contents")) + L"Contents\\Resources\\";
    }

    // A plug-in that is not a bundle (a CLAP) keeps its Resources folder beside its binary, as on Linux.
    if (!isEditor)
    {
        std::error_code ec;
        if (const auto resources = getBundleContentsFolder() / L"Resources"; se_fs::is_directory(resources, ec))
            return (resources / L"").wstring();
    }

    return getImbeddedFileFolder();
#elif defined(__APPLE__)
    std::string result;

    CFBundleRef br = CreatePluginBundleRef();

    if ( br )
    {
        CFURLRef url2 = CFBundleCopyResourcesDirectoryURL (br);
        char filePath2[PATH_MAX] = "";
        if (url2)
        {
            if (CFURLGetFileSystemRepresentation (url2, true, (UInt8*)filePath2, PATH_MAX))
            {
                result = filePath2;
            }
            CFRelease(url2);
        }
        ReleasePluginBundleRef(br);
    }

    return Utf8ToWstring(result.c_str());
#else
    // Linux VST3 bundles are plain folders: <name>.vst3/Contents/x86_64-linux/<name>.so
    // with resources at <name>.vst3/Contents/Resources/. Non-bundled executables
    // resolve to a Resources folder beside the binary.
    return (getBundleContentsFolder() / "Resources" / "").wstring();
#endif
}

std::wstring BundleInfo::getImbeddedFileFolder()
{
	std::wstring result;

#if defined( _WIN32 )

	/*
	// VST VERSION STORE IMBEDDED FILES IN A SUB-FOLDER WITH SAME NAME AS DLL
	std::wstring sub_folder = StripExtension(StripPath(std::wstring(full_path)));
	default_path = default_path + sub_folder + (L"\ \");
	*/

	result = gmpi_dynamic_linking::MP_GetDllFilename();
	// Chop off trailing filename
	size_t p = result.find_last_of('\\') + 1;  // VST plugin is already in sub-folder. Strip off filename, keep slash.
	result = result.substr(0, p);

#else // Mac.
    
    result = getSemFolder();

	size_t p = result.find_last_of('/') + 1;  // Strip off ", keep slash.
	result = result.substr(0, p) + L"Resources/";

#endif

	return result;
}

// Plugins only.
se_fs::path BundleInfo::getUserDocumentFolder()
{
#if defined( _WIN32 )

	// Correct folder (user presets). [MYDOCUMENTS]/VST3 Presets/$COMPANY/$PLUGIN-NAME/
	wchar_t myDocumentsPath[MAX_PATH];
	SHGetFolderPathW(nullptr, CSIDL_MYDOCUMENTS, nullptr, SHGFP_TYPE_CURRENT, myDocumentsPath);
	return se_fs::path{ myDocumentsPath } / L"";

#else // Mac.
    // getpwuid returns the real home directory even when sandboxed,
    // whereas getenv("HOME") returns the container path in a sandbox.
    const struct passwd* pwd = getpwuid(getuid());
    if (pwd)
        return se_fs::path{ pwd->pw_dir };

    const char *homeDir = getenv("HOME");
    if(homeDir)
        return se_fs::path{ homeDir };
#if 0
    // sandboxed returns:    "/Users/jeffmcclintock/Library/Containers/com.synthedit.SynthEditMac/Data/SynthEdit Projects/skins/"
    const char *homeDir = getenv("HOME");
    
    if(homeDir)
        return se_fs::path{ homeDir };
    
    const struct passwd* pwd = getpwuid(getuid());
    if (pwd)
        return se_fs::path{ pwd->pw_dir };
#endif
    
	return {};
#endif
}

// Shared, all-users document folder. Used for resources installed once per
// machine and shared by every user (skins, prefabs), rather than the
// per-user folder returned by getUserDocumentFolder().
se_fs::path BundleInfo::getCommonDocumentFolder()
{
#if defined( _WIN32 )

	// "All Users" / Public documents. e.g. C:\Users\Public\Documents
	wchar_t commonDocumentsPath[MAX_PATH];
	SHGetFolderPathW(nullptr, CSIDL_COMMON_DOCUMENTS, nullptr, SHGFP_TYPE_CURRENT, commonDocumentsPath);
	return se_fs::path{ commonDocumentsPath } / L"";

#else // Mac.
	// No equivalent "All Users Documents" location, and a shared path risks
	// sandbox-access surprises, so keep the existing per-user folder.
	return getUserDocumentFolder();
#endif
}

void BundleInfo::initPresetFolder(const char* manufacturer, const char* product)
{
#ifdef _WIN32
    std::wstring res{ L"C:\\ProgramData\\" };
#else
	// "~/Library/Application Support/" solves issues with permissions in macOS
    auto res = Utf8ToWstring(settingsPath()) + PLATFORM_PATH_SLASH_L;
#endif

    res += Utf8ToWstring(manufacturer) + PLATFORM_PATH_SLASH_L + Utf8ToWstring(product) + PLATFORM_PATH_SLASH_L;
    res += std::wstring(L"USER Presets") + PLATFORM_PATH_SLASH_L;

    presetFolder = res;
}

std::wstring BundleInfo::getGlobalPresetFolder()
{
    // Derived from the per-user presetFolder by swapping its root, so it tracks
    // whatever vendor/plugin layout getPresetFolder() uses for either format.
    const std::wstring user = getPresetFolder();
    if (user.empty())
        return {};

#if defined( _WIN32 )
    // <MyDocuments>\VST3 Presets\... -> <PublicDocuments>\VST3 Presets\...
    const std::wstring userRoot = getUserDocumentFolder().wstring();
    const std::wstring commonRoot = getCommonDocumentFolder().wstring();
    if (!userRoot.empty() && user.compare(0, userRoot.size(), userRoot) == 0)
        return commonRoot + user.substr(userRoot.size());

    return {};
#else
    // ~/Library/Audio/Presets/... -> /Library/Audio/Presets/... (strip the home prefix).
    const std::wstring home = getUserDocumentFolder().wstring();
    if (!home.empty() && user.compare(0, home.size(), home) == 0)
        return user.substr(home.size());

    return {};
#endif
}

#if 0
std::wstring BundleInfo::getPresetFolder()
{
    // TODO: Mac VST?
#if defined( _WIN32 )
    // Correct folder (user presets). [MYDOCUMENTS]/VST3 Presets/$COMPANY/$PLUGIN-NAME/
    wchar_t myDocumentsPath[MAX_PATH];
    SHGetFolderPathW(nullptr, CSIDL_MYDOCUMENTS, nullptr, SHGFP_TYPE_CURRENT, myDocumentsPath);
    std::wstring myDocuments(myDocumentsPath);
    std::wstring vst3PresetFolder{ myDocuments };

    vst3PresetFolder += L"VST3 Presets\\";

    // Add Company name.
    auto factory = MyVstPluginFactory::GetInstance();

    vst3PresetFolder =
        vst3PresetFolder +
        Utf8ToWstring(factory->getVendorName()) + L"\ \" +       // Vendor
        Utf8ToWstring(factory->getProductName()) + L"\ \";       // Product.

    return vst3PresetFolder;
#else
    // Mac.
    assert(!info_.vendorName.empty());
    
	std::wstring result;

    // User's ~/Library/Audio/Presets/Vendor/MySynth/
    std::wstring pluginName;
    {
        auto dllname = gmpi_dynamic_linking::MP_GetDllFilename();
        
        auto p1 = dllname.find(L".component/");
        pluginName = dllname.substr(0, p1);
        p1 = pluginName.find_last_of('/') + 1;
        pluginName = pluginName.substr(p1);
    }
    
    result = getUserDocumentFolder();
    
    // Note: !!! This folder may not exist, which will result in presets being saved in 'Documents' (and never scanned by preset browser)
    // might be prefereable to check if this directory exists, and if not fallback to 'Documents' on mac
    result = result.wstring() + L"/Library/Audio/Presets/";

	result = result + Utf8ToWstring(info_.vendorName) + L"/"+ pluginName + L"/";

	return result;
#endif
}
#endif

std::string sanitizedResourceIdString(const char* resourceId)
{
    std::string s(resourceId);
    std::replace(s.begin(), s.end(), '.', '_');
    std::replace(s.begin(), s.end(), ' ', '_');

    return s;
}

// determin if an EMBEDDED resource exists
bool BundleInfo::ResourceExists([[maybe_unused]] const char* resourceId)
{
#if (GMPI_IS_PLATFORM_JUCE==1)
    int unused = 0;
    return se2juce_getNamedResource(sanitizedResourceIdString(resourceId).c_str(), unused);
#endif

    return false;
}

std::string BundleInfo::getResource( const char* resourceId )
{
#if (GMPI_IS_PLATFORM_JUCE==1)
	int size = 0;
	auto data = se2juce_getNamedResource(sanitizedResourceIdString(resourceId).c_str(), size);
	return std::string(data, static_cast<size_t>(size));
#else

#if defined(_WIN32)

	HMODULE ghInst;
	{
		gmpi_dynamic_linking::DLL_HANDLE temp = 0;
		gmpi_dynamic_linking::MP_GetDllHandle(&temp);
		ghInst = (HMODULE)temp;
	}

	// Load SynthEdit project file from resource.
	std::wstring resourceIdw = JmUnicodeConversions::Utf8ToWstring(resourceId);
	HRSRC hRsrc = ::FindResourceW(ghInst, resourceIdw.c_str(), L"DATA" );
    if (hRsrc)
    {
        auto size = SizeofResource(ghInst, hRsrc);
        BYTE* lpRsrc = (BYTE*)LoadResource(ghInst, hRsrc);
        BYTE* locked_mem = (BYTE*)LockResource((HANDLE)lpRsrc);

        const char* projectFile = (char*)locked_mem;
        std::string r(projectFile, (size_t)size);

        UnlockResource((HANDLE)lpRsrc);
        FreeResource((HANDLE)lpRsrc);

        return r;
    }

    // fallback to loading resource from bundle resource folder.
	const auto path = getResourceFolder() + Utf8ToWstring(resourceId);

    {
		// Open the stream to 'lock' the file.
		std::ifstream f(path, std::ios::in | std::ios::binary);

        if (f.fail())
        {
            _RPTN(_CRT_WARN, "BundleInfo::getResource() failed to open file '%s' : %s\n", resourceId, strerror(errno));
            return {};
        }

		// Obtain the size of the file.
		f.seekg(0, std::ios::end);
		const size_t fileSize = f.tellg();
		f.seekg(0);

		// Create a buffer.
		std::string result(fileSize, '\0');

		// Read the whole file into the buffer.
		f.read(result.data(), fileSize);

        return result;
    }

#elif !defined(__APPLE__)
    // Linux: no embedded-resource scheme; load from the bundle's Resources folder.
    if (!resourceId)
        return {};

    const se_fs::path path = se_fs::path(getResourceFolder()) / resourceId;

    std::ifstream f(path, std::ios::in | std::ios::binary);
    if (f.fail())
        return {};

    f.seekg(0, std::ios::end);
    const size_t fileSize = f.tellg();
    f.seekg(0);

    std::string result(fileSize, '\0');
    f.read(result.data(), fileSize);

    return result;
#else
    // NOTE: On IOS, resources are in the main app folder, not in the Plugin (appx) which is in the Plugins folder of the main app. e.g. SE_IOS_APP.app/Plugins/SE_IOS_audiounit.appx/...
    // So in XCode add resources to the APP not the appx target.
    std::string result;

	if ( resourceId == 0 )
		return "";
    
	if ( resourceId[0] == '/')
	{
		// it's an absolute path, we can use it as is
		// platformHandle = fopen (res.u.name, "rb");
	}
    CFBundleRef br = CreatePluginBundleRef();
	if (br ) // getBundleRef ())
	{
		CFStringRef cfStr = CFStringCreateWithCString (nullptr, resourceId, kCFStringEncodingUTF8);
		if (cfStr)
		{
			CFURLRef url = CFBundleCopyResourceURL (br, cfStr, 0, nullptr);
			if (url)
			{
				char filePath[PATH_MAX];
				if (CFURLGetFileSystemRepresentation (url, true, (UInt8*)filePath, PATH_MAX))
				{
					FILE* fp = fopen (filePath, "rb");
                    //char *source = nullptr;
                    long bufsize = 0;
                    if (fp != nullptr) {
                        /* Go to the end of the file. */
                        if (fseek(fp, 0L, SEEK_END) == 0) {
                            /* Get the size of the file. */
                            bufsize = ftell(fp);
                            if (bufsize == -1) { /* Error */ }
                            
                            /* Allocate our buffer to that size. */
                            result.resize(bufsize);
                            
                            /* Go back to the start of the file. */
                            if (fseek(fp, 0L, SEEK_SET) == 0) { /* Error */ }
                            
                            /* Read the entire file into memory. */
                            size_t newLen = fread((void*)result.data(), sizeof(char), bufsize, fp);
                            if (newLen == 0) {
                                fputs("Error reading file", stderr);
                            }
                        }
                        fclose(fp);
                    }
  				}
				CFRelease (url);
			}
			CFRelease (cfStr);
		}
        ReleasePluginBundleRef(br);
	}
	return result;
#endif
#endif // JUCE
}

int32_t BundleInfo::getPluginId() // 4-character VST2 code to identify presets.
{
    assert(-1 != info_.pluginId || isEditor);
	return info_.pluginId;
}

const BundleInfo::pluginInformation& BundleInfo::getPluginInfo()
{
    return info_;
}

void BundleInfo::initPluginInfo()
{
#if 1 // def SELIB_HAS_FILESYSTEM
    const se_fs::path path(gmpi_dynamic_linking::MP_GetDllFilename());

    // are we in the editor?
	auto filename = path.filename().wstring();
    {
        isEditor =
            filename.find(L"SynthEdit2.exe") != std::string::npos ||
            filename == L"SynthEdit" || // mac app
            filename.find(L"SynthEditCL") != std::string::npos ||
            filename.find(L"SynthEditWayland") != std::string::npos ||
            filename.find(L"SynthEdit.") != std::string::npos ||
            filename.find(L"_tests") != std::string::npos ||
            filename.find(L"TIDE") == 0;

        isCommandLine = filename.find(L"SynthEditCL") != std::string::npos;
    }

    // are we in a bundle? path contains "/Contents/" and it's parent folder has an extension (.app, .vst3, .component)
    pluginIsBundle = false;
    {
        bool parent_has_extension{};
        for(auto it = path.begin(); it != path.end(); ++it)
        {
            if(parent_has_extension && *it == "Contents")
            {
                pluginIsBundle = true;
                break;
            }

            parent_has_extension = (*it).has_extension();
        }
    }
#else
    const auto path = gmpi_dynamic_linking::MP_GetDllFilename();
    isEditor =
        path.find(L"SynthEdit2.exe") != std::string::npos ||
        path.find(L"SynthEditMac.app") != std::string::npos ||
        path.find(L"SynthEditCL") != std::string::npos ||
        path.find(L"SynthEdit.") != std::string::npos ||
        path.find(L"_tests") != std::string::npos ||
        path.find(L"TIDE") == 0;

    pluginIsBundle = path.find(L".vst3/Contents") != std::string::npos || path.find(L".vst3\\Contents") != std::string::npos;
#endif
    
//    if(pluginIsBundle)
    semFolder = (getBundleContentsFolder() / L"PlugIns" / "").wstring(); // blank is a trailing slash

    // Dev-tree fallback. Installed builds (SynthEditCL.exe in
    // %ProgramFiles%/SynthEditCL/, SynthEdit.app on macOS, etc.) ship with
    // their factory modules at <bundle>/PlugIns/, so the line above is
    // exactly right and the block below short-circuits at first-iteration
    // exists() check. But running a dev build directly out of the build/
    // tree (build/SynthEditCL/Debug/SynthEditCL.exe, build/tests/Debug/
    // synth_ui_tests.exe) puts no PlugIns folder next to the exe — so
    // walk up looking for a sibling SynthEdit2/PlugIns/, the curated set
    // of pre-built modules in the SE16 source repo. Only triggers when
    // the bundle-default doesn't exist, so it's a no-op for installed
    // users and a quiet convenience for repo contributors.
    if (!se_fs::exists(semFolder))
    {
        se_fs::path dir(path);
        dir = dir.parent_path();
        se_fs::path prev;
        while (!dir.empty() && dir != prev && dir != dir.root_path())
        {
            const auto candidate = dir / L"SynthEdit2" / L"PlugIns";
            std::error_code ec;
            if (se_fs::exists(candidate, ec))
            {
                // Trailing slash matches the format of the line above.
                semFolder = (candidate / "").wstring();
                break;
            }
            prev = dir;
            dir = dir.parent_path();
        }
    }

    if (isEditor)
        return;

    // Plugins load factory xml
    const auto factoryXml = getResource("factory.se.xml");

    tinyxml2::XMLDocument doc;
    doc.Parse(factoryXml.c_str());

    if (doc.Error())
    {
        // The same silent failure the VST3 factory carried until now: with no
        // factory XML, pluginName, vendorName and the ids below stay empty, every
        // caller downstream treats those defaults as fact, and nothing anywhere
        // reports a problem. Name the folder -- when a bundle-path change is the
        // cause, that single line makes it obvious, which is precisely what was
        // missing from SynthEdit run 33016817363.
        //
        // stderr, not a dialog: this can run during a host's plugin scan.
        std::cerr
            << "SynthEdit: could not read factory.se.xml -- this plugin has no identity.\n"
            << "  looked in : " << WStringToUtf8(getResourceFolder()) << "\n"
            << "  reason    : "
            << (factoryXml.empty()
                ? "the resource is missing or empty"
                : std::string(doc.ErrorName()) + " (line " + std::to_string(doc.ErrorLineNum()) + ")")
            << std::endl;

        assert(false);
        return; // initPluginInfoFromWrappedSem();
    }

    {
        // block: Vendor
        auto pElem = doc.FirstChildElement();

        // should always have a valid root but handle gracefully if it does
        if (pElem)
        {
            assert(strcmp(pElem->Value(), "Factory") == 0);

            const auto vendorE = pElem->FirstChildElement( "Vendor" );
            info_.vendorName = vendorE->Attribute("Name");

            auto plugins = pElem->FirstChildElement("Plugins");
            assert(plugins); // Got to have one.
            auto pluginNode = plugins->FirstChildElement("Plugin");
            assert(pluginNode); // Got to have one.

            auto plugin = pluginNode->ToElement();

            // plugin->QueryStringAttribute("Name", &info_.pluginName);
            const char* temp{};
            if (tinyxml2::XML_SUCCESS == plugin->QueryStringAttribute("Name", &temp))
            {
                info_.pluginName = temp;
            }

            // plugin->QueryStringAttribute("subCategories", &info_.subCategories);
            if (tinyxml2::XML_SUCCESS == plugin->QueryStringAttribute("subCategories", &temp))
            {
                info_.subCategories = temp;
            }
            // plugin->QueryStringAttribute("ManufacturerId", &info_.manufacturerId);
            if (tinyxml2::XML_SUCCESS == plugin->QueryStringAttribute("ManufacturerId", &temp))
            {
                info_.manufacturerId = temp;
            }
            std::string tempId;
            //plugin->QueryStringAttribute("PluginID", &tempId);
            if (tinyxml2::XML_SUCCESS == plugin->QueryStringAttribute("PluginID", &temp))
            {
                info_.pluginId = static_cast<int32_t>(std::stoul(temp, nullptr, 10));
            }

            plugin->QueryBoolAttribute("outputsAsStereoPairs", &info_.outputsAsStereoPairs);
            plugin->QueryBoolAttribute("monoUseOk", &info_.monoUseOk);
            plugin->QueryBoolAttribute("emulateIgnorePC", &info_.emulateIgnorePC);
            plugin->QueryIntAttribute("numMidiIn", &info_.midiInputCount);
            if(info_.midiInputCount)
                plugin->QueryBoolAttribute("vst316ChanCc", &info_.vst3Emulate16ChanCcs);

            {
                int latencyConstraint{};
                plugin->QueryIntAttribute("latencyCompensation", &latencyConstraint);
                switch (latencyConstraint)
                {
                case 2:
                    info_.latencyConstraint = ElatencyContraintType::Full;
                    break;
                case 1:
                    info_.latencyConstraint = ElatencyContraintType::Constrained;
                    break;
               default:
                    info_.latencyConstraint = ElatencyContraintType::Off;
                    break;
                };
            }

            plugin->QueryIntAttribute("inputCount", &info_.inputCount);
            plugin->QueryIntAttribute("outputCount", &info_.outputCount);

            {
                const auto outputNameList = plugin->Attribute("outputNames");
                it_enum_list it(JmUnicodeConversions::Utf8ToWstring(outputNameList));
                for (it.First(); !it.IsDone(); it.Next())
                {
                    auto e = it.CurrentItem();
                    info_.outputNames.push_back(JmUnicodeConversions::WStringToUtf8(e->text));
                }
            }
        }
    }
    
    //preset folder for AU2 plugins
    {
        // User's ~/Library/Audio/Presets/Vendor/MySynth/
        auto dllname = gmpi_dynamic_linking::MP_GetDllFilename();

        auto p1 = dllname.find(L".component/");
        if(p1 != std::string::npos)
        {
            auto pluginName = dllname.substr(0, p1);
            p1 = pluginName.find_last_of(L"\\/") + 1;
            pluginName = pluginName.substr(p1);

            auto result = getUserDocumentFolder();
            
            // Latest advice: ~/Music/Audio Music Apps/MYCOMPANY/MYPLUGIN/
            // https://www.kvraudio.com/forum/viewtopic.php?p=5548801#p5548801

            // Note: !!! This folder may not exist, which will result in presets being saved in 'Documents' (and never scanned by preset browser)
            // might be preferable to check if this directory exists, and if not fallback to 'Documents' on mac
            result = result.wstring() + L"/Library/Audio/Presets/";

            presetFolder = result.wstring() + Utf8ToWstring(info_.vendorName) + L"/"+ pluginName + L"/";
         }
    }

    // Default preset folder, for plugin formats that don't set their own (the GMPI
    // plugin behind the wrappers, i.e. every Linux export). Without it the preset
    // browser has nowhere to scan and 'Save Preset' has no folder to create.
    // The VST3 factory and SE2JUCE overwrite this later with the same or their own location.
    // Same place ExportAsPlugin writes the factory *.vstpreset files, the VST3 user preset location:
    // Windows: [MyDocuments]/VST3 Presets/$COMPANY/$PLUGIN-NAME/
    // Linux:   $HOME/.vst3/presets/$COMPANY/$PLUGIN-NAME/
    // https://steinbergmedia.github.io/vst3_dev_portal/pages/Technical+Documentation/Locations+Format/Preset+Locations.html
    if (presetFolder.empty() && !info_.vendorName.empty() && !info_.pluginName.empty())
    {
        const auto root = getUserDocumentFolder();
        if (!root.empty())
        {
            presetFolder =
            (
#if defined(__APPLE__)
                root / "Library" / "Audio" / "Presets"
#elif defined(__linux__)
                root / ".vst3" / "presets"
#else
                root / "VST3 Presets"
#endif
                / se_fs::path(Utf8ToWstring(info_.vendorName))
                / se_fs::path(Utf8ToWstring(info_.pluginName))
                / ""    // trailing slash
            ).wstring();
        }
    }
}
