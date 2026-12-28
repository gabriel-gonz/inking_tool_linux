#pragma once

#include <chrono>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace mint_ink {

/**
 * @brief Recuerda la secuencia de IDs de diapositiva de una presentación.
 *
 * Leerla completa cuesta varias llamadas al editor por diapositiva. Se reutiliza
 * mientras coincidan el total y la posición de la diapositiva activa; caduca
 * para recoger los cambios de orden que no afecten a ninguno de los dos.
 */
class SlideSequenceCache {
public:
    using Clock = std::chrono::steady_clock;
    static constexpr std::chrono::seconds kMaxAge{10};

    void store(std::wstring path, std::vector<std::string> ids, Clock::time_point now) {
        path_ = std::move(path);
        ids_ = std::move(ids);
        stored_at_ = now;
    }

    // `active_index` empieza en 1. Devuelve nullptr si hay que releerla.
    [[nodiscard]] const std::vector<std::string>* find(
        const std::wstring& path, long count, long active_index,
        const std::string& active_id, Clock::time_point now) const {
        if (ids_.empty() || path != path_ || now - stored_at_ > kMaxAge) return nullptr;
        if (count != static_cast<long>(ids_.size())) return nullptr;
        if (active_index < 1 || active_index > count) return nullptr;
        return ids_[static_cast<std::size_t>(active_index - 1)] == active_id ? &ids_ : nullptr;
    }

private:
    std::wstring path_;
    std::vector<std::string> ids_;
    Clock::time_point stored_at_{};
};

}  // namespace mint_ink
