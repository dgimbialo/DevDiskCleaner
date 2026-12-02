#include "ddc/Model.h"

namespace ddc {

const wchar_t* RiskId(Risk r) {
    switch (r) {
    case Risk::Safe: return L"safe";
    case Risk::PackageCache: return L"packageCache";
    case Risk::Unused: return L"unused";
    case Risk::Used: return L"used";
    case Risk::Forbidden: return L"forbidden";
    }
    return L"unused";
}

const wchar_t* RiskLabel(Risk r) {
    switch (r) {
    case Risk::Safe: return L"Безпечно";
    case Risk::PackageCache: return L"Кеш пакетів";
    case Risk::Unused: return L"Не використовується";
    case Risk::Used: return L"Використовується";
    case Risk::Forbidden: return L"Заборонено";
    }
    return L"";
}

bool ParseRisk(const std::wstring& id, Risk& out) {
    for (Risk r : {Risk::Safe, Risk::PackageCache, Risk::Unused, Risk::Used, Risk::Forbidden}) {
        if (id == RiskId(r)) {
            out = r;
            return true;
        }
    }
    return false;
}

namespace {
const Action kActions[] = {Action::Delete,        Action::Contents,     Action::RecycleBin,
                           Action::HibernateOff,  Action::VsInstaller,  Action::QtMaintenance,
                           Action::AppsSettings,  Action::Manual};
}

const wchar_t* ActionId(Action a) {
    switch (a) {
    case Action::Delete: return L"delete";
    case Action::Contents: return L"contents";
    case Action::RecycleBin: return L"recycleBin";
    case Action::HibernateOff: return L"hibernateOff";
    case Action::VsInstaller: return L"vsInstaller";
    case Action::QtMaintenance: return L"qtMaintenance";
    case Action::AppsSettings: return L"appsSettings";
    case Action::Manual: return L"manual";
    }
    return L"manual";
}

const wchar_t* ActionLabel(Action a) {
    switch (a) {
    case Action::Delete: return L"видалити";
    case Action::Contents: return L"очистити вміст";
    case Action::RecycleBin: return L"очистити Кошик";
    case Action::HibernateOff: return L"вимкнути гібернацію (powercfg /h off)";
    case Action::VsInstaller: return L"через Visual Studio Installer";
    case Action::QtMaintenance: return L"через Qt Maintenance Tool";
    case Action::AppsSettings: return L"через «Програми та засоби»";
    case Action::Manual: return L"лише відкрити папку";
    }
    return L"";
}

bool ParseAction(const std::wstring& id, Action& out) {
    for (Action a : kActions) {
        if (id == ActionId(a)) {
            out = a;
            return true;
        }
    }
    return false;
}

bool ActionRemovesFiles(Action a) {
    return a == Action::Delete || a == Action::Contents || a == Action::RecycleBin || a == Action::HibernateOff;
}

}  // namespace ddc
