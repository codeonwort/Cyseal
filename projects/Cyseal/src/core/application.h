#pragma once

#include "int_types.h"
#include <string>

enum class EApplicationReturnCode : int32
{
	Ok          = 0,
	RandomError = 1
};

struct ApplicationCreateParams
{
	void*        nativeWindowHandle  = nullptr;
	std::wstring applicationName     = L"ApplicationName";
	int32        numProgramArguments = 0;       // C++ main function arguments
	wchar_t**    programArguments    = nullptr; // C++ main function arguments
};

class ApplicationBase
{
public:
	virtual ~ApplicationBase() {}

	virtual EApplicationReturnCode launch(const ApplicationCreateParams& createParams) = 0;
};
