/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_CONSOLE_LINE_EDITOR_H
#define PARAS_CONSOLE_LINE_EDITOR_H

/**
 * @file ConsoleLineEditor.h
 * @brief Builds command lines from single characters, for consoles that receive
 *        raw characters (UART, the FreeRTOS POSIX simulator's stdin) rather
 *        than whole lines.
 *
 * No OS dependencies; used by FreeRTOSConsole and tested on Linux
 * (tests/ConsoleLineEditorTest.cpp).
 *
 *  - CR, LF and CR LF all end a line (CR LF counts once).
 *  - Backspace (0x08) and DEL (0x7F) erase the last character.
 *  - Other control characters are ignored.
 *  - Lines longer than maxLength are truncated; the rest of the line is
 *    dropped and the line is flagged as overflowed.
 *  - With echo on, typed characters and erasures are echoed (needed on a
 *    serial terminal; a Linux terminal in cooked mode echoes by itself).
 */

#include <cstddef>
#include <string>

namespace paras {
namespace shell {

/**
 * @brief Builds lines from single characters (serial consoles): backspace,
 *        CR/LF in any combination, a length limit and optional echo.
 */
class ConsoleLineEditor
{
public:
    explicit ConsoleLineEditor(std::size_t maxLength = 256, bool echo = false)
        : maxLength_(maxLength), echo_(echo), lastWasCR_(false), overflowed_(false) {}

    /** @brief Echo typed characters back (for terminals that do not echo). */
    void setEcho(bool echo) { echo_ = echo; }

    /**
     * @brief Feed one character.
     *
     * Returns true when a line is complete; it is then moved into `line`.
     * `echo` receives what should be written back to the terminal (empty if
     * nothing).
     */
    bool feed(char c, std::string& line, std::string& echo)
    {
        echo.clear();

        if(c == '\n' && lastWasCR_)
        {
            lastWasCR_ = false;     /* second half of CR LF */
            return false;
        }
        lastWasCR_ = (c == '\r');

        if(c == '\r' || c == '\n')
        {
            line.swap(buffer_);
            buffer_.clear();
            lastOverflowed_ = overflowed_;
            overflowed_ = false;
            if(echo_)
                echo = "\r\n";
            return true;
        }

        if(c == '\b' || c == 0x7F)
        {
            if(!buffer_.empty())
            {
                buffer_.erase(buffer_.size() - 1);
                if(echo_)
                    echo = "\b \b";
            }
            return false;
        }

        if(static_cast<unsigned char>(c) < 0x20 && c != '\t')
            return false;

        if(buffer_.size() >= maxLength_)
        {
            overflowed_ = true;
            return false;
        }

        buffer_ += c;
        if(echo_)
            echo.assign(1, c);
        return false;
    }

    /**
     * @brief True if the line most recently returned by feed() was truncated.
     */
    bool lastLineOverflowed() const { return lastOverflowed_; }

    /** @brief Partial line typed so far (e.g. to discard at end of input). */
    const std::string& pending() const { return buffer_; }

private:
    std::size_t maxLength_;
    bool echo_;
    bool lastWasCR_;
    bool overflowed_;
    bool lastOverflowed_ = false;
    std::string buffer_;
};

} // namespace shell
} // namespace paras

#endif
