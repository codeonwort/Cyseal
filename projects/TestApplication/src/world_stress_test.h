#pragma once

#include "world.h"

#include <vector>

class StaticMesh;

class World_StressTest : public World
{
public:
	virtual void onInitialize() override;
	virtual void onTick(float deltaSeconds) override;
	virtual void onTerminate() override;

private:
	StaticMesh* ground = nullptr;
	std::vector<StaticMesh*> boxes;
};
