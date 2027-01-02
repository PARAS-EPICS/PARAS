/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PSEQ_LOADER_H
#define PSEQ_LOADER_H

/**
 * @file SeqLoader.h
 * @brief Reads a state machine definition (JSON) into a Definition.
 *
 * Macros are expanded first, as dbLoadRecords does: "$(P)" and
 * "$(NAME=default)". SEQ, the application's PV prefix, is taken from the
 * macros, else from the environment variable SEQ, else "SEQ:".
 *
 * Every check happens here; a file that loads is one the engine can run. An
 * error names the file, the state and the part that is wrong.
 */

#include "SeqDefinition.h"

#include <functional>
#include <string>

namespace pseq {

/* Tells the loader whether a BSP function name is registered (null: any). */
/**
 * @brief A "call" action names a C++ function of the board support package
 *        (BSP), registered by the IOC (FunctionRegistry).
 *
 * The loader asks this function whether a name exists, so a misspelt name fails
 * at load time.
 */
typedef std::function<bool(const std::string&)> FunctionCheck;

/**
 * @brief loadText: from a string (tests); loadFile: from a file.
 *
 * Both return false with a message in `error`; on success `out` holds the
 * checked Definition. `macros` is the same "P=LINAC:,N=1" string dbLoadRecords
 * takes.
 */
bool loadText(const std::string& text, const std::string& source, const std::string& macros,
              Definition& out, std::string& error, const FunctionCheck& functionExists = FunctionCheck());

bool loadFile(const std::string& path, const std::string& macros, Definition& out, std::string& error,
              const FunctionCheck& functionExists = FunctionCheck());

/**
 * @brief Expands $(NAME) and $(NAME=default) in `text` as the loader does, with
 *        SEQ from the macros, else the environment, else "SEQ:" (returned in
 *        `seq`).
 */
bool expandMacros(const std::string& text, const std::string& source, const std::string& macros,
                  std::string& out, std::string& seq, std::string& error);

/** @brief "2 s", "500 ms", "1.5s", "2 min", or a bare number of seconds. */
bool parseDuration(const std::string& text, int64_t& ms);

/** @brief Compiles `text` over the PV names of `def` (names become A..L). */
bool compileExpression(const Definition& def, const std::string& text, bool needMonitored, Expression& out,
                       std::string& error);

} // namespace pseq

#endif
