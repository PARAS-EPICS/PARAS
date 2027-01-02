/* SPDX-License-Identifier: LicenseRef-PARAS */
#ifndef PARAS_CALC_ENGINE_H
#define PARAS_CALC_ENGINE_H

/**
 * @file CalcEngine.h
 * @brief Expressions of the EPICS calc and calcout records (CALC, OCAL).
 *
 * Variables A..L (the record's inputs) and VAL (its previous value);
 * assignment to A..L with ":=", statements separated by ";" (the last one
 * is the result). Operators, from highest to lowest precedence:
 *
 *   unary - + ! ~ NOT       ^ ** (power)        * / %      + -
 *   << >> >>>               < <= > >=           = == != #
 *   & AND                   XOR                 | OR       &&      ||
 *   ?:                      :=                  ;
 *
 * Comparisons and logical operators give 1 or 0. Bitwise operators and %
 * work on 32-bit integers (as EPICS: values are truncated to int32; >>>
 * shifts the unsigned value). Functions: ABS SQR SQRT EXP LN LOG LOGE LOG10
 * CEIL FLOOR NINT SIN COS TAN ASIN ACOS ATAN ATAN2 SINH COSH TANH FMOD,
 * MIN MAX (any number of arguments), ISNAN ISINF FINITE; constants PI D2R
 * R2D and RNDM (random 0..1). Numbers: decimal, exponent, 0x hex.
 */

#include <memory>
#include <string>

namespace paras {

struct CalcNode;

/**
 * @brief A CALC expression (calc, calcout records): compiled once from text
 *        with the EPICS syntax, then evaluated with the current inputs A..L.
 */
class CalcExpression
{
public:
    CalcExpression();
    ~CalcExpression();
    CalcExpression(const CalcExpression&) = delete;
    CalcExpression& operator=(const CalcExpression&) = delete;

    /**
     * @brief Compile `text`; false with `error` set (position and reason) if
     *        invalid.
     *
     * An empty expression is valid and evaluates to 0.
     */
    bool compile(const std::string& text, std::string& error);

    /**
     * @brief Evaluate with inputs A..L (12 values, updated by assignments) and
     *        VAL.
     */
    double evaluate(double* args, double val) const;

    /** @brief True after a successful compile(). */
    bool compiled() const { return ok_; }

private:
    std::unique_ptr<CalcNode> root_;
    bool ok_;
};

/**
 * @brief One-shot convenience: compile and evaluate; false if `text` is
 *        invalid.
 */
bool calcEvaluate(const std::string& text, double* args, double val, double& result,
                  std::string& error);

} // namespace paras

#endif
