// L001 - Created by RavenFrostStudios.
// Copyright (c) 2026 RavenFrostStudios.

#include "../compiler/manifest.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>

using namespace l001;
namespace fs = std::filesystem;

static int cases = 0;

static void require(bool condition, std::string_view message) {
    if (!condition) throw std::runtime_error(std::string(message));
}

static void write(const fs::path& path, std::string_view content) {
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary);
    if (!out) throw std::runtime_error("cannot create test fixture");
    out << content;
}

static void expect_error(const fs::path& manifest, std::string_view code,
                         std::string_view message) {
    try { (void)resolve_manifest(manifest); }
    catch (const ManifestError& error) {
        std::string text = error.what();
        require(text.find(code) != std::string::npos &&
                text.find(message) != std::string::npos, text);
        ++cases;
        return;
    }
    throw std::runtime_error("manifest unexpectedly resolved: " + manifest.string());
}

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    try {
        fs::path temp = fs::canonical(argv[1]);
        fs::path root = temp / "project";
        fs::path manifest = root / "l001.toml";
        fs::path alpha = root / "deps/alpha";
        fs::path beta = root / "deps/beta";
        write(root / "src/main.l001", "module app; fn main() -> I32 { return 0; }\n");
        write(alpha / "src/lib.l001", "module alpha; fn value() -> I32 { return 1; }\n");
        write(beta / "src/lib.l001", "module beta; fn value() -> I32 { return 2; }\n");
        write(beta / "l001.toml",
              "[project]\nname = 'beta'\nlanguage = '0.1'\nentry = 'src/lib.l001'\n");
        write(alpha / "l001.toml",
              "[project]\nname = 'alpha'\nlanguage = '0.1'\nentry = 'src/lib.l001'\n"
              "[dependencies]\nbeta = { path = '../beta' }\n");
        write(root / "native/wrap.c", "int wrap(void) { return 1; }\n");
        write(root / "native/path with spaces.c", "int spaced(void) { return 2; }\n");
        write(root / "native/include/wrap.h", "int wrap(void);\n");
        write(root / "native/libhelper.a", "fixture archive bytes\n");

        const std::string baseline =
            "# local manifest\n[project]\nname = \"app\"\nlanguage = \"0.1\"\n"
            "entry = \"src/main.l001\"\n"
            "[build]\ntarget = \"host\"\nprofile = \"debug\"\n"
            "[dependencies]\nalpha = { path = \"deps/alpha\" }\n"
            "[native]\nsources = [\"native/wrap.c\", \"native/path with spaces.c\"]\n"
            "include_dirs = [\"native/include\"]\n"
            "libraries = [\"m\", \"native/libhelper.a\"]\n";
        write(manifest, baseline);
        auto first = resolve_manifest(manifest);
        require(first.name == "app" && first.language == "0.1" &&
                first.target == "host" && first.profile == "debug", "project/build fields");
        ++cases;
        require(first.entry == fs::canonical(root / "src/main.l001") &&
                first.dependencies.size() == 1 && first.dependencies[0].name == "alpha" &&
                first.dependencies[0].path == "deps/alpha", "local dependency resolution");
        ++cases;
        require(first.native_sources.size() == 2 && first.native_include_dirs.size() == 1 &&
                first.native_libraries.size() == 2 && !first.native_libraries[0].local_file &&
                first.native_libraries[0].value == "m" && first.native_libraries[1].local_file,
                "native input classification");
        ++cases;
        require(first.native_sources[0].path == "native/wrap.c" &&
                first.native_sources[1].path == "native/path with spaces.c", "native input order");
        ++cases;
        require(first.lock_data() == resolve_manifest(manifest).lock_data(), "repeatable lock data");
        ++cases;
        fs::path copy = temp / "project_copy";
        fs::copy(root, copy, fs::copy_options::recursive);
        auto copied_lock = resolve_manifest(copy / "l001.toml").lock_data();
        require(copied_lock == first.lock_data(), "equivalent checkout changed lock data");
        ++cases;
        require(first.lock_data().find("toolchain = \"unselected\"") != std::string::npos &&
                first.lock_data().find("hash_algorithm = \"fnv1a64\"") != std::string::npos,
                "honest lock metadata");
        ++cases;

        const std::string equivalent =
            "[native]\nlibraries = ['m', './native/libhelper.a']\n"
            "include_dirs = ['native/include']\n"
            "sources = [\n './native/wrap.c', # comment\n 'native/path with spaces.c',\n]\n"
            "[dependencies.alpha]\npath = './deps/alpha'\n"
            "[build]\nprofile = 'debug'\ntarget = 'host'\n"
            "[project]\nentry = './src/main.l001'\nlanguage = '0.1'\nname = 'app'\n";
        write(manifest, equivalent);
        auto same = resolve_manifest(manifest);
        require(same.lock_data() == first.lock_data(), "equivalent manifests changed lock data");
        ++cases;
        write(manifest, baseline);

        write(beta / "src/lib.l001", "module beta; fn value() -> I32 { return 3; }\n");
        auto changed_beta = resolve_manifest(manifest);
        require(changed_beta.dependencies[0].content_hash != first.dependencies[0].content_hash &&
                changed_beta.lock_data() != first.lock_data(), "transitive dependency edit not hashed");
        ++cases;
        write(beta / "src/lib.l001", "module beta; fn value() -> I32 { return 2; }\n");
        write(alpha / "src/lib.l001", "module alpha; fn value() -> I32 { return 8; }\n");
        require(resolve_manifest(manifest).dependencies[0].content_hash != first.dependencies[0].content_hash,
                "local dependency source edit not hashed");
        ++cases;
        write(alpha / "src/lib.l001", "module alpha; fn value() -> I32 { return 1; }\n");
        write(root / "native/wrap.c", "int wrap(void) { return 9; }\n");
        require(resolve_manifest(manifest).native_sources[0].hash != first.native_sources[0].hash,
                "native source edit not hashed");
        ++cases;
        write(root / "native/wrap.c", "int wrap(void) { return 1; }\n");
        write(root / "native/include/wrap.h", "int wrap(void); /* changed */\n");
        require(resolve_manifest(manifest).native_include_dirs[0].hash != first.native_include_dirs[0].hash,
                "native include edit not hashed");
        ++cases;
        write(root / "native/include/wrap.h", "int wrap(void);\n");
        write(root / "src/main.l001", "module app; fn main() -> I32 { return 1; }\n");
        require(resolve_manifest(manifest).entry_hash != first.entry_hash, "entry edit not hashed");
        ++cases;
        write(root / "src/main.l001", "module app; fn main() -> I32 { return 0; }\n");
        write(manifest, baseline + "\n# harmless comment\n");
        require(resolve_manifest(manifest).manifest_hash == first.manifest_hash,
                "comment changed semantic manifest hash");
        ++cases;
        write(manifest,
              "[project]\nname='app'\nlanguage='0.1'\nentry='src/main.l001'\n"
              "[build]\nprofile='release'\n"
              "[dependencies]\nalpha={path='deps/alpha'}\n"
              "[native]\nsources=['native/wrap.c', 'native/path with spaces.c']\n"
              "include_dirs=['native/include']\n"
              "libraries=['m', 'native/libhelper.a']\n");
        require(resolve_manifest(manifest).manifest_hash != first.manifest_hash,
                "profile change did not alter semantic manifest hash");
        ++cases;
        write(manifest, baseline);

        fs::path external = temp / "external";
        write(external / "wrap.c", "int external(void) { return 1; }\n");
        write(external / "include/api.h", "int external(void);\n");
        write(manifest, baseline + "external_roots = ['../external']\n");
        auto configured = resolve_manifest(manifest);
        require(configured.native_external_roots.size() == 1 &&
                configured.native_external_roots[0] == external.generic_string(),
                "configured external root metadata");
        ++cases;
        write(manifest,
              "[project]\nname='app'\nlanguage='0.1'\nentry='src/main.l001'\n"
              "[native]\nexternal_roots=['../external']\n"
              "sources=['../external/wrap.c']\ninclude_dirs=['../external/include']\n");
        auto external_input = resolve_manifest(manifest);
        require(external_input.native_sources[0].path == (external / "wrap.c").generic_string() &&
                external_input.native_include_dirs[0].path == (external / "include").generic_string(),
                "explicit external inputs");
        ++cases;
        write(root / "resolved.lock", first.lock_data());

        write(manifest, baseline + "script = 'touch PWNED'\n");
        expect_error(manifest, "L001-CONFIG-003", "native.script");
        write(manifest, baseline + "\n[scripts]\nbuild = 'touch PWNED'\n");
        expect_error(manifest, "L001-CONFIG-003", "unsupported table 'scripts'");
        write(manifest, baseline + "\n[dependencies.bad]\ngit = 'https://example.invalid/x'\n");
        expect_error(manifest, "L001-CONFIG-003", "dependencies.bad.git");
        write(manifest, baseline + "\n[dependencies.bad]\npath = 'https://example.invalid/x'\n");
        expect_error(manifest, "L001-CONFIG-004", "network or empty path");
        write(manifest, baseline + "\n[dependencies.bad]\npath = '../missing'\n");
        expect_error(manifest, "L001-CONFIG-004", "missing or wrong-kind local path");
        write(manifest,
              "[project]\nname='app'\nlanguage='0.1'\nentry='missing.l001'\n");
        expect_error(manifest, "L001-CONFIG-004", "missing or wrong-kind local path");
        write(manifest,
              "[project]\nname='app'\nlanguage='0.1'\nentry='../external/wrap.c'\n");
        expect_error(manifest, "L001-CONFIG-004", "entry is outside project root");
        write(manifest,
              "[project]\nname='app'\nlanguage='0.1'\nentry='src/main.l001'\n"
              "[native]\nsources=['missing.c']\n");
        expect_error(manifest, "L001-CONFIG-004", "missing or wrong-kind local path");
        write(manifest,
              "[project]\nname='app'\nlanguage='0.1'\nentry='src/main.l001'\n"
              "[native]\ninclude_dirs=['missing']\n");
        expect_error(manifest, "L001-CONFIG-004", "missing or wrong-kind local path");
        write(manifest,
              "[project]\nname='app'\nlanguage='0.1'\nentry='src/main.l001'\n"
              "[native]\nlibraries=['native/missing.a']\n");
        expect_error(manifest, "L001-CONFIG-004", "missing or wrong-kind local path");
        write(manifest,
              "[project]\nname='app'\nlanguage='0.1'\nentry='src/main.l001'\n"
              "[native]\nsources=['../external/wrap.c']\n");
        expect_error(manifest, "L001-CONFIG-004", "outside configured roots");
        write(manifest,
              "[project]\nname='app'\nlanguage='0.1'\nentry='src/main.l001'\n"
              "[native]\ninclude_dirs=['../external/include']\n");
        expect_error(manifest, "L001-CONFIG-004", "outside configured roots");
        write(manifest,
              "[project]\nname='app'\nlanguage='0.1'\nentry='src/main.l001'\n"
              "[native]\nexternal_roots=['../not-present']\n");
        expect_error(manifest, "L001-CONFIG-004", "missing or wrong-kind local path");
        write(manifest,
              "[project]\nname='app'\nlanguage='0.1'\nentry='src/main.l001'\n"
              "[native]\nsources=['/tmp/unconfigured.c']\n");
        expect_error(manifest, "L001-CONFIG-004", "absolute path is not allowed");
        write(manifest,
              "[project]\nname='app'\nlanguage='0.1'\nentry='src/main.l001'\n"
              "[native]\nsources=[\"native/\\u0000.c\"]\n");
        expect_error(manifest, "L001-CONFIG-004", "control byte in local path");

        fs::create_symlink(external / "wrap.c", root / "native/escape.c");
        write(manifest,
              "[project]\nname='app'\nlanguage='0.1'\nentry='src/main.l001'\n"
              "[native]\nsources=['native/escape.c']\n");
        expect_error(manifest, "L001-CONFIG-004", "outside configured roots");

        write(manifest,
              "[project]\nname='app'\nlanguage='0.1'\nentry='src/main.l001'\n"
              "[native]\nsources=['$(touch${IFS}PWNED).c']\n");
        expect_error(manifest, "L001-CONFIG-004", "missing or wrong-kind local path");
        require(!fs::exists(root / "PWNED") && !fs::exists(temp / "PWNED"),
                "shell-like source data executed");
        ++cases;
        write(root / "$(touch${IFS}PWNED).c", "int literal_name(void) { return 0; }\n");
        auto literal_shell_name = resolve_manifest(manifest);
        require(literal_shell_name.native_sources[0].path == "$(touch${IFS}PWNED).c" &&
                !fs::exists(root / "PWNED") && !fs::exists(temp / "PWNED"),
                "existing shell-like filename was not treated as data");
        ++cases;
        write(manifest,
              "[project]\nname='app'\nlanguage='0.1'\nentry='src/main.l001'\n"
              "[native]\nlibraries=['$(touch${IFS}PWNED)']\n");
        expect_error(manifest, "L001-CONFIG-003", "invalid native library name");
        require(!fs::exists(root / "PWNED") && !fs::exists(temp / "PWNED"),
                "shell-like library data executed");
        ++cases;
        write(manifest,
              "[project]\nname='app'\nlanguage='0.1'\nentry='src/main.l001'\n"
              "[native]\nlibraries=['-Wl,evil']\n");
        expect_error(manifest, "L001-CONFIG-003", "invalid native library name");

        write(manifest, baseline + "sources = []\n");
        expect_error(manifest, "L001-CONFIG-002", "duplicate key");
        write(manifest,
              "[project]\nname='app\nlanguage='0.1'\nentry='src/main.l001'\n");
        expect_error(manifest, "L001-CONFIG-002", "control character in string");
        write(manifest,
              "[project]\nname='app'\nlanguage='0.1'\nentry='src/main.l001'\n"
              "[build]\nprofile = true\n");
        expect_error(manifest, "L001-CONFIG-002", "unsupported TOML value");
        write(manifest, baseline);
        write(alpha / "l001.toml",
              "[project]\nname='alpha'\nlanguage='0.1'\nentry='src/lib.l001'\n"
              "[dependencies]\napp = { path = '../..' }\n");
        expect_error(manifest, "L001-CONFIG-006", "cyclic local dependency");
        write(alpha / "l001.toml",
              "[project]\nname = 'alpha'\nlanguage = '0.1'\nentry = 'src/lib.l001'\n"
              "[dependencies]\nbeta = { path = '../beta' }\n");
        fs::create_symlink(external / "wrap.c", alpha / "escape.c");
        expect_error(manifest, "L001-CONFIG-005", "symlink in local dependency");

        std::cout << "L001_CASES=" << cases << "\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "manifest fixture: " << error.what() << '\n';
        return 1;
    }
}
