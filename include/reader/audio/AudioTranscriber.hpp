#pragma once

#include <vector>
#include <string>
#include <memory>

class AudioTranscriber {
public:
    explicit AudioTranscriber(const std::string& modelPath);
    ~AudioTranscriber(); // Destructor must be declared here and defined in .cpp

    AudioTranscriber(const AudioTranscriber&) = delete;
    AudioTranscriber& operator=(const AudioTranscriber&) = delete;

    std::string transcribeFile(const std::string& filePath);
    std::string transcribeSamples(const std::vector<float>& samples);

private:
    class Impl;
    std::unique_ptr<Impl> pImpl;
};
