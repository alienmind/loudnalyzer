#pragma once

#include "PluginProcessor.h"

/** What a report says besides the measurements. */
struct ReportTexts
{
    juce::String artist, album, date;
    juce::StringArray titles;   // by track, may be shorter than the album
};

/** The whole album as a PDF: the table, every recommendation, and for each track its loudness and its spectrum with the
    places the recommendations are about. Letters outside Western Europe become a question mark. */
juce::MemoryBlock makePdfReport(const AlbumView&, const norm::Settings&, const ReportTexts&);
