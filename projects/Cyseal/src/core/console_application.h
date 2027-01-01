#pragma once

#include "application.h"

class ConsoleApplication : public ApplicationBase
{
public:
	virtual EApplicationReturnCode launch(const ApplicationCreateParams& createParams) override
	{
		onExecute(createParams.numProgramArguments, createParams.programArguments);

		return EApplicationReturnCode::Ok;
	}

protected:
	virtual void onExecute(int numProgramArguments, wchar_t* programArguments[]) = 0;
};
