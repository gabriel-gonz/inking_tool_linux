#pragma once

#include <filesystem>

namespace mint_ink {

enum class PresenceChange {
    NONE,
    APPEARED,
    DISAPPEARED
};

/**
 * @brief Confirma cuándo algo aparece o desaparece entre sondeos.
 *
 * Los sondeos de ventanas son ruidosos (transiciones, repintados), así que un
 * cambio solo se informa tras varias lecturas consecutivas. La primera lectura
 * fija el estado inicial sin informar nada.
 */
class PresenceTracker {
public:
    explicit PresenceTracker(int confirmations) : confirmations_(confirmations) {}

    PresenceChange update(bool present) noexcept {
        if (state_ == State::UNKNOWN) {
            state_ = present ? State::PRESENT : State::ABSENT;
            return PresenceChange::NONE;
        }
        if (present == (state_ == State::PRESENT)) {
            changes_ = 0;
            return PresenceChange::NONE;
        }
        if (++changes_ < confirmations_) return PresenceChange::NONE;
        changes_ = 0;
        state_ = present ? State::PRESENT : State::ABSENT;
        return present ? PresenceChange::APPEARED : PresenceChange::DISAPPEARED;
    }

    // Hay una desaparición en curso, aún sin confirmar.
    [[nodiscard]] bool disappearing() const noexcept {
        return state_ == State::PRESENT && changes_ > 0;
    }

private:
    enum class State { UNKNOWN, PRESENT, ABSENT };

    int confirmations_;
    int changes_{0};
    State state_{State::UNKNOWN};
};

// LibreOffice y ONLYOFFICE mantienen este archivo mientras el documento sigue
// abierto, también cuando se cierra una pestaña y la ventana permanece.
[[nodiscard]] inline std::filesystem::path office_lock_path(
    const std::filesystem::path& document) {
    std::filesystem::path name{".~lock."};
    name += document.filename();
    name += "#";
    return document.parent_path() / name;
}

}  // namespace mint_ink
