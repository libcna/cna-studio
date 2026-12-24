// SPDX-License-Identifier: MS-PL
#pragma once

#include "CNA/Gameplay/Component.hpp"
#include "CNA/Gameplay/ComponentType.hpp"

/** @file Things.hpp @brief What stands about in the scenes: cells, doors, levers, rafts, lamps. */
class Cell final : public CNA::Gameplay::Behaviour
{
public:
    static void describe(CNA::Gameplay::ComponentType<Cell>& type);
    std::string kind;

protected:
    void onStart() override;
    void onUpdate(float elapsed) override;

private:
    float age_ = 0.0f;
};

/** @brief Leads to another scene, and says there where one arrives. */
class Portal final : public CNA::Gameplay::Behaviour
{
public:
    static void describe(CNA::Gameplay::ComponentType<Portal>& type);
    std::string scene;
    std::string arrival;

protected:
    void onUpdate(float elapsed) override;
};

/** @brief Sets a flag of the saved game when it is pulled. */
class Lever final : public CNA::Gameplay::Behaviour
{
public:
    static void describe(CNA::Gameplay::ComponentType<Lever>& type);
    std::string flag;

protected:
    void onUpdate(float elapsed) override;

private:
    float turned_ = 45.0f;
};

/** @brief Goes up while its flag is set. */
class Door final : public CNA::Gameplay::Behaviour
{
public:
    static void describe(CNA::Gameplay::ComponentType<Door>& type);
    std::string flag;
    float rise = 3.0f;

protected:
    void onStart() override;
    void onFixedUpdate(float elapsed) override;

private:
    float up_ = 0.0f;
    float shut_ = 0.0f;
};

/** @brief Goes there and back, resting at both ends, and carries what stands on it. */
class Platform final : public CNA::Gameplay::Behaviour
{
public:
    static void describe(CNA::Gameplay::ComponentType<Platform>& type);
    CNA::Gameplay::Vector3 by;
    float seconds = 4.0f;
    float rest = 1.0f;

protected:
    void onStart() override;
    void onFixedUpdate(float elapsed) override;

private:
    CNA::Gameplay::Vector3 from_;
    float age_ = 0.0f;
};

class OilCan final : public CNA::Gameplay::Behaviour
{
protected:
    void onStart() override;
    void onUpdate(float elapsed) override;
};

class Flicker final : public CNA::Gameplay::Behaviour
{
protected:
    void onStart() override;
    void onUpdate(float elapsed) override;

private:
    float bright_ = 1.0f;
    float age_ = 0.0f;
};

class Turn final : public CNA::Gameplay::Behaviour
{
public:
    static void describe(CNA::Gameplay::ComponentType<Turn>& type);
    float speed = 30.0f;

protected:
    void onUpdate(float elapsed) override;
};

/** @brief A camera that goes round something, for the menu and the end. */
class Drift final : public CNA::Gameplay::Behaviour
{
public:
    static void describe(CNA::Gameplay::ComponentType<Drift>& type);
    CNA::Gameplay::Vector3 around;
    float distance = 30.0f;
    float height = 6.0f;

protected:
    void onUpdate(float elapsed) override;

private:
    float age_ = 0.0f;
};
