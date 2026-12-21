// SPDX-License-Identifier: GPL-3.0-or-later

#include "background.h"

#include <starbench/gpu.h>
#include <starbench/process.h>

#include <QCoreApplication>

#include <exception>
#include <new>

namespace starbench::app {

// The context is not one of the interface's (source_texts.h): inside a SourceTexts scope these
// texts are English, as the MCP server's answers must be.
QString out_of_memory_text() {
    return QCoreApplication::translate("starbench::app::StepFailure",
                                       "There is not enough memory for this step. Close other "
                                       "images or programs and try again.");
}

Failure failure_from(const std::exception_ptr& exception) {
    try {
        std::rethrow_exception(exception);
    } catch (const ProcessCancelled&) {
        return {Failure::Kind::cancelled, {}};
    } catch (const GpuError& error) {
        return {Failure::Kind::gpu_failed, QString::fromStdString(error.what())};
    } catch (const std::bad_alloc&) {
        return {Failure::Kind::out_of_memory, out_of_memory_text()};
    } catch (const std::exception& error) {
        // ProcessError, ParameterError, ImageIoError and other errors of the engine: their
        // messages are written for the user.
        return {Failure::Kind::failed, QString::fromStdString(error.what())};
    } catch (...) {
        return {Failure::Kind::failed,
                QCoreApplication::translate("starbench::app::StepFailure",
                                            "The step failed for an unknown reason.")};
    }
}

QString failure_message(const Failure& failure) {
    return failure.kind == Failure::Kind::out_of_memory ? out_of_memory_text() : failure.message;
}

} // namespace starbench::app
