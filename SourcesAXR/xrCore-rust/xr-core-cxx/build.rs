use std::env;
use std::fs;
use std::path::{Path, PathBuf};
use std::process::Command;

fn find_visual_studio() -> PathBuf {
    if let Ok(path) = env::var("XR_VS_PATH") {
        if !path.is_empty() {
            return PathBuf::from(path);
        }
    }

    if let Ok(pf86) = env::var("ProgramFiles(x86)") {
        let vswhere = Path::new(&pf86)
            .join("Microsoft Visual Studio")
            .join("Installer")
            .join("vswhere.exe");
        if vswhere.is_file() {
            if let Ok(output) = Command::new(&vswhere)
                .args([
                    "-latest",
                    "-products",
                    "*",
                    "-requires",
                    "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
                    "-property",
                    "installationPath",
                ])
                .output()
            {
                if output.status.success() {
                    let path = String::from_utf8_lossy(&output.stdout).trim().to_string();
                    if !path.is_empty() {
                        return PathBuf::from(path);
                    }
                }
            }
        }
    }

    PathBuf::from(r"D:\Program Files\Microsoft Visual Studio\18\Community")
}

fn main() {
    let manifest = PathBuf::from(env::var("CARGO_MANIFEST_DIR").expect("manifest dir"));
    let rust_root = manifest.parent().expect("xrCore-rust dir").to_path_buf();
    let sources = rust_root.parent().expect("SourcesAXR dir").to_path_buf();
    let engine_root = sources.parent().expect("MarXRay dir").to_path_buf();
    let xr_core_dir = sources.join("xrCore");

    cxx_build::bridge("src/lib.rs")
        .include("include")
        .std("c++17")
        .compile("xr-core-cxx");

    println!("cargo:rerun-if-changed=src/lib.rs");
    println!("cargo:rerun-if-changed=include");
    println!("cargo:rerun-if-changed={}", xr_core_dir.display());
    println!(
        "cargo:rerun-if-changed={}",
        xr_core_dir.join("xrCoreLib.vcxproj").display()
    );
    println!("cargo:rerun-if-env-changed=XR_XRCORE_CONFIG");
    println!("cargo:rerun-if-env-changed=XR_VS_PATH");

    let profile = env::var("PROFILE").unwrap_or_default();
    let config = env::var("XR_XRCORE_CONFIG").unwrap_or_else(|_| {
        if profile == "release" {
            "Release".to_string()
        } else {
            "Mixed".to_string()
        }
    });

    let vs = find_visual_studio();
    let vcvars = vs.join("VC/Auxiliary/Build/vcvars64.bat");
    let msbuild = vs.join("MSBuild/Current/Bin/MSBuild.exe");
    let project = xr_core_dir.join("xrCoreLib.vcxproj");
    let out_dir = PathBuf::from(env::var("OUT_DIR").expect("OUT_DIR"));
    let resource = out_dir.join("xrCore.res");
    let lib_dir = engine_root
        .join("OutputDirectory")
        .join("Libraries")
        .join(&config);
    fs::create_dir_all(&lib_dir).expect("libraries dir");

    let solution_dir = sources.display().to_string().replace('\\', "/");
    let batch_path = out_dir.join("build_xrcore.bat");
    let batch = format!(
        "@echo off\r\n\
         call \"{}\" >nul 2>&1\r\n\
         if errorlevel 1 exit /b 1\r\n\
         \"{}\" \"{}\" /p:Configuration={} /p:Platform=x64 /p:SolutionDir={}/ /m:1 /v:m /nologo\r\n\
         if errorlevel 1 exit /b 1\r\n\
         rc /nologo /fo \"{}\" /I \"{}\" \"{}\"\r\n",
        vcvars.display(),
        msbuild.display(),
        project.display(),
        config,
        solution_dir,
        resource.display(),
        xr_core_dir.display(),
        xr_core_dir.join("xrCore.rc").display()
    );
    fs::write(&batch_path, batch).expect("write build batch");

    let output = Command::new("cmd")
        .arg("/C")
        .arg(&batch_path)
        .output()
        .expect("run msbuild for xrCoreLib");
    if !output.status.success() {
        eprintln!("batch: {}", batch_path.display());
        eprintln!("{}", String::from_utf8_lossy(&output.stdout));
        eprintln!("{}", String::from_utf8_lossy(&output.stderr));
        panic!(
            "xrCoreLib build failed for configuration {} (exit {:?})",
            config,
            output.status.code()
        );
    }

    let native_dirs = [
        lib_dir.clone(),
        engine_root.join("SDK").join("libraries"),
        engine_root
            .join("OutputDirectory")
            .join("Libraries")
            .join(&config),
    ];
    for dir in &native_dirs {
        println!("cargo:rustc-link-search=native={}", dir.display());
    }

    println!("cargo:rustc-link-lib=static=xrCoreLib");
    if lib_dir.join("CxImage.lib").is_file() {
        println!("cargo:rustc-link-lib=static=CxImage");
    }
    println!(
        "cargo:rustc-link-arg=/WHOLEARCHIVE:{}",
        lib_dir.join("xrCoreLib.lib").display()
    );

    for lib in [
        "xrAPI",
        "DxErr",
        "ucrt",
        "userenv",
        "ws2_32",
        "bcrypt",
        "ntdll",
        "Synchronization",
        "AccessMFS",
        "jpeg",
        "kernel32",
        "user32",
        "gdi32",
        "winspool",
        "comdlg32",
        "advapi32",
        "shell32",
        "ole32",
        "oleaut32",
        "uuid",
        "odbc32",
        "odbccp32",
    ] {
        println!("cargo:rustc-link-lib={}", lib);
    }

    println!("cargo:rustc-link-arg=/LARGEADDRESSAWARE");
    println!("cargo:rustc-link-arg=/DYNAMICBASE:NO");
    println!("cargo:rustc-link-arg=/SUBSYSTEM:WINDOWS");
    println!("cargo:rustc-link-arg=/NODEFAULTLIB:xrcore.lib");
    println!("cargo:rustc-link-arg=/NODEFAULTLIB:xrcoreB.lib");
    println!(
        "cargo:rustc-link-arg=/IMPLIB:{}",
        lib_dir.join("xrCore.lib").display()
    );
    println!("cargo:rustc-link-arg={}", resource.display());
}

