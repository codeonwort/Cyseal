#include "app.h"
#include "core/assertion.h"

// NOTE: Actual client rect can be smaller than this size!!!
// Cyseal uses the client rect for GUI logic and GPU rendering.
#define WINDOW_WIDTH  1600
#define WINDOW_HEIGHT 900

WindowsApplication* app = nullptr;

int APIENTRY wWinMain(
	_In_     HINSTANCE hInstance,
	_In_opt_ HINSTANCE hPrevInstance,
	_In_     LPWSTR    lpCmdLine,
	_In_     int       nCmdShow)
{
	UNREFERENCED_PARAMETER(hPrevInstance);

	int32 numArgs = 0;
	LPWSTR* wCmdArgs = ::CommandLineToArgvW(lpCmdLine, &numArgs);

	app = new TestApplication;
	app->setWindowTitle(L"Hello world");
	app->setWindowPosition(200, 200);
	app->setWindowSize(WINDOW_WIDTH, WINDOW_HEIGHT);

	ApplicationCreateParams createParams{
		.nativeWindowHandle  = hInstance,
		.applicationName     = L"TestApplication",
		.numProgramArguments = numArgs,
		.programArguments    = wCmdArgs,
	};
	
	// Enters the main loop.
	EApplicationReturnCode ret = app->launch(createParams);

	CHECK(ret == EApplicationReturnCode::Ok);

	::LocalFree(wCmdArgs);

	return 0;
}
