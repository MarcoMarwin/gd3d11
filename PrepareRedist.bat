@ECHO OFF
SET "TARGET_DIR=%1"


CD "%~dp0"

mkdir "%TARGET_DIR%\Remaster\Shaders"
Xcopy "D3D11Engine\Shaders\*" "%TARGET_DIR%\Remaster\Shaders" /y /s

Xcopy "blobs\data" "%TARGET_DIR%\Remaster\data\" /y /s
Xcopy "blobs\Meshes" "%TARGET_DIR%\Remaster\Meshes\" /y /s
Xcopy "blobs\Textures" "%TARGET_DIR%\Remaster\Textures\" /y /s
Xcopy "blobs\Fonts" "%TARGET_DIR%\Remaster\Fonts\" /y /s


Xcopy "blobs\libs\*" "%TARGET_DIR%\" /y /s

