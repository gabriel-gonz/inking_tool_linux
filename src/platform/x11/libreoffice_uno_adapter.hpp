#pragma once

#include "core/presentation_adapter.hpp"

#ifndef _WIN32

#include <string>

namespace mint_ink {

// Adaptador Linux para LibreOffice Impress. Se comunica con el puente UNO
// externo para no introducir dependencias del SDK UNO en el binario C++.
class LibreOfficeUnoAdapter final : public IPresentationAdapter {
public:
    explicit LibreOfficeUnoAdapter(std::string bridge_script, unsigned int port = 2002);

    void set_expected_document(const DetectedDocument& document);

    [[nodiscard]] FocusedApp application() const noexcept override;
    [[nodiscard]] PresentationAdapterCapabilities capabilities() const noexcept override;
    [[nodiscard]] std::optional<PresentationSnapshot> inspect() override;
    [[nodiscard]] const std::string& last_error() const noexcept { return last_error_; }
    bool save(const DetectedDocument& document, std::string* error_out = nullptr) override;

private:
    [[nodiscard]] bool run_bridge(const char* action, const std::string& expected_path,
                                  std::string* stdout_text, std::string* error_out) const;

    std::string bridge_script_;
    unsigned int port_{2002};
    DetectedDocument expected_document_{};
    std::string last_error_;
};

}  // namespace mint_ink

#endif
