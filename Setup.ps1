# This script serves:
# - Download and unzip large contents.
# - Download and build third-party libraries.

# Run this script with execution policy like this:
# > powershell -ExecutionPolicy Bypass -File Setup.ps1

#
# Script arguments
#
Param (
	[Switch]$skipdownload,
	[Switch]$skipbuild
)

# For test
$dry_run = $false

$should_download = !($PSBoundParameters.ContainsKey('skipdownload'))

$zip_list = @(
	# Format: (url, zip_dir, zip_filename, unzip_dir)
	@(
		'https://github.com/microsoft/DirectXShaderCompiler/releases/download/v1.8.2505.1/dxc_2025_07_14.zip',
		'external',
		'dxc_2025_07_14.zip',
		'external/dxc'
	),
	@(
		'https://github.com/microsoft/DirectX-Headers/archive/refs/tags/v1.616.0.zip',
		'external',
		'dx12_v1.616.0.zip',
		'external/dx12'
	),
	@(
		'https://github.com/KhronosGroup/SPIRV-Reflect/archive/refs/tags/vulkan-sdk-1.4.321.0.zip',
		'external',
		'spirv-reflect-1.4.321.0.zip',
		'external/vulkan'
	),
	@(
		'https://github.com/NVIDIA-RTX/STBN/archive/refs/tags/v1.0.0.zip',
		'external',
		'NVidiaSTBN.zip',
		'external/NVidiaSTBN'
	),
	@(
		'https://github.com/RenderKit/oidn/releases/download/v2.3.2/oidn-2.3.2.x64.windows.zip',
		'external',
		'IntelOpenImageDenoise.zip',
		'external/IntelOpenImageDenoise'
	),
	@(
		'https://benedikt-bitterli.me/resources/pbrt-v4/bedroom.zip',
		'external',
		'pbrt4_bedroom.zip',
		'external/pbrt4_bedroom'
	),
	@(
		'https://benedikt-bitterli.me/resources/pbrt-v4/house.zip',
		'external',
		'pbrt4_house.zip',
		'external/pbrt4_house'
	),
	@(
		'https://benedikt-bitterli.me/resources/pbrt-v4/veach-mis.zip',
		'external',
		'pbrt4_veach_mis.zip',
		'external/pbrt4_veach_mis'
	),
	@(
		'https://benedikt-bitterli.me/resources/pbrt-v4/dining-room.zip',
		'external',
		'pbrt4_dining_room.zip',
		'external/pbrt4_dining_room'
	),
	@(
		'https://github.com/ocornut/imgui/archive/refs/tags/v1.89.3.zip',
		'external',
		'dear_imgui_v1.89.3.zip',
		'external/dear_imgui'
	),
	@(
		'http://www.humus.name/Textures/Footballfield.zip',
		'external',
		'skybox_Footballfield.zip',
		'external/skybox_Footballfield'
	),
	@(
		'http://www.humus.name/Textures/Meadow.zip',
		'external',
		'skybox_Meadow.zip',
		'external/skybox_Meadow'
	),
	@(
		'http://www.humus.name/Textures/IceRiver.zip',
		'external',
		'skybox_IceRiver.zip',
		'external/skybox_IceRiver'
	),
	@(
		'https://ambientcg.com/get?file=Bricks105_1K-JPG.zip',
		'external',
		'ambientcg-bricks105-1k-jpg.zip',
		'external/ambientcg-bricks105-1k-jpg'
	)
)

$post_unzip_list = @(
	# Format: (zip_path, unzip_dir)
	@(
		'external/NVidiaSTBN/STBN-1.0.0/Assets/STBN.zip',
		'external/NVidiaSTBNUnzippedAssets/'
	),
	# Silly powershell
	$null
)

#
# Utilities
#
function Not-A-Drill {
	return $dry_run -eq $false
}
function Download-URL {
	Param ($webclient, $target_url, $target_path)
	if (Test-Path $target_path -PathType Leaf) {
		Write-Host "   ", $target_path, "already exists, will be skipped." -ForegroundColor Green
	} else {
		if (Not-A-Drill) {
			#Write-Host "url: ", $target_url -ForegroundColor Green
			#Write-Host "target: ", $target_path -ForegroundColor Green
			#Write-Host "Downloading..." -ForegroundColor Green
			$webclient.DownloadFile($target_url, $target_path)
			#Write-Host "Download finished."
		}
	}
}
function Clear-Directory {
	Param ($dir)
	Write-Host "Clear directory:", $dir -ForegroundColor Green
	if (Not-A-Drill) {
		if (Test-Path $dir) {
			Remove-Item -Recurse -Force $dir
		}
		New-Item -ItemType Directory -Force -Path $dir
	}
}
function Ensure-Subdirectory {
	Param ($dir)
	Write-Host "Ensure directory:", $dir
	if (Not-A-Drill) {
		New-Item -ItemType Directory -Path $dir -Force | Out-Null
	}
}
function Unzip {
	Param ($zip_filepath, $unzip_dir)
	Write-Host "    Unzip to:", $unzip_dir
	if (Not-A-Drill) {
		if (Test-Path $unzip_dir) {
			Remove-Item -Recurse -Force $unzip_dir
		}
		Expand-Archive -Path $zip_filepath -DestinationPath $unzip_dir
	}
}

#
# Download contents and unzip
#
$num_zip_files = $zip_list.length
if ($should_download) {
	Write-Host "Download zip files... (count=$num_zip_files)" -ForegroundColor Green
	$webclient = New-Object System.Net.WebClient
	
	foreach ($desc in $zip_list) {
		$content_url = $desc[0]
		$content_zip_dir = $desc[1]
		$content_zip_name = $desc[2]
		$content_unzip_dir = $desc[3]
		
		Ensure-Subdirectory "$pwd/$content_zip_dir/"
		Write-Host ">" $content_zip_name "(" $content_url ")" #-ForegroundColor Green
		
		$zip_path = "$pwd/$content_zip_dir/$content_zip_name"
		$unzip_dir = "$pwd/$content_unzip_dir"
		Download-URL $webclient $content_url $zip_path
		Write-Host "Downloaded: " $zip_path
		Unzip $zip_path $unzip_dir
	}
	
	# TODO: How to close connection
	#$webclient.Close()
} else {
	Write-Host "Skip download due to -skipdownload" -ForegroundColor Green
}

#
# Unzipped files might have another zip inside
#
$num_post_unzip_files = $post_unzip_list.length
if ($num_post_unzip_files -gt 0) {
	Write-Host "Post unzip process... (count=$num_post_unzip_files)" -ForegroundColor Green
	foreach ($desc in $post_unzip_list) {
		if ($desc -eq $null) {
			continue
		}
		$zip_fullpath = $desc[0]
		$unzip_dir = $desc[1]
		
		Ensure-Subdirectory "$pwd/$unzip_dir/"
		Write-Host ">" $unzip_dir #-ForegroundColor Green
		
		Unzip $zip_fullpath $unzip_dir
	}
}

#
# Copy third party binaries to bin/
#
Ensure-Subdirectory "$pwd/bin/Debug"
Ensure-Subdirectory "$pwd/bin/Release"
Copy-Item -Path "$pwd/external/dxc/bin/x64/dxcompiler.dll" -Destination "$pwd/bin/Debug"
Copy-Item -Path "$pwd/external/dxc/bin/x64/dxcompiler.dll" -Destination "$pwd/bin/Release"
Copy-Item -Path "$pwd/external/dxc/bin/x64/dxil.dll" -Destination "$pwd/bin/Debug"
Copy-Item -Path "$pwd/external/dxc/bin/x64/dxil.dll" -Destination "$pwd/bin/Release"
Copy-Item -Path "$pwd/external/IntelOpenImageDenoise/oidn-2.3.2.x64.windows/bin/*.dll" -Destination "$pwd/bin/Debug"
Copy-Item -Path "$pwd/external/IntelOpenImageDenoise/oidn-2.3.2.x64.windows/bin/*.dll" -Destination "$pwd/bin/Release"