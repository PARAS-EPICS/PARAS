# Commenting rules and API documentation (Doxygen)

PARAS is read by people learning how an EPICS IOC works, so its code is
commented at teaching level. From PARAS 5.12.0 the comments are in
**Doxygen (Javadoc) style**. Doxygen turns them into browsable HTML pages:
every file, class, function and member, with the text you wrote, the source
and class diagrams.

These rules apply to PARAS base and to every package of the site
(paras-apps, paras-gateway, paras-archiver, paras-sequencer, support modules,
IOCs, examples and tutorials). Third-party code (`thirdparty/`, vendored
libraries) keeps its own style and is not checked.

## The documentation pages

```sh
sudo apt install doxygen graphviz     # once; graphviz draws the diagrams
make docs-api                         # in PARAS base or in any TOP
xdg-open build/docs/api/html/index.html
```

- In PARAS base, `make docs-api` runs `tools/api_docs.py`, which writes the
  Doxyfile and runs doxygen. The `Doxyfile` in base is the same settings, for
  running `doxygen` by hand.
- In a TOP (an IOC, a support module, an extension), `make docs-api` uses the
  tool of the PARAS core named in `configure/RELEASE`.
- In the site, `tools/api-docs.sh` documents every package and writes
  `build/api-docs/index.html` with a link to each.
- CI builds the same pages on every push; they are the `paras-api-docs`
  artifact of the run, and a release carries them as
  `paras-api-docs-<tag>.tar.gz`.
- Doxygen's complaints are in `build/docs/api/doxygen-warnings.log`.

The pages show every protocol, feature and OS port at once (the `#if`
macros are all defined for Doxygen), so code for RTEMS, uC/OS-III, Zephyr and
FreeRTOS appears next to the Linux code.

## The rules

Checked by `make check-comments` (`tools/check_comments.py`):

| Rule | What |
|------|------|
| R1 | Every C and C++ file has a file block: `/** @file NAME @brief ... */` |
| R2 | Every class, struct, union and enum has a Doxygen comment just above it |
| R3 | Every function has a Doxygen comment: above its definition, or above its declaration in the header |

Not checked by the tool, but expected in review:

- R4: data members, enum values and constants have a comment, usually a
  trailing `///<` one.
- R5: comments inside function bodies are plain `//` comments that explain the
  steps. They are not Doxygen comments, so they do not go in the pages.
- R6: a comment says what the code is for and why it does what it does, in
  plain sentences. It does not repeat the code.

`make check-comments` prints a count per folder; `--list` prints each
finding. In base, `make check-comments CHECK_COMMENTS_STRICT=YES` fails when
anything is missing.

## File block

Right after the SPDX line (which stays a line of its own), before the
include guard or after it:

```cpp
/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file PVAUDP.h
 * @brief The pvAccess UDP side: name searches and beacons.
 *
 * Clients broadcast "who has X?" on port 5076; a search is answered only for
 * names this IOC serves, with the TCP (or TLS) address to connect to.
 * @date Aug 6, 2026
 * @author radhika
 */
```

- `@brief` is one sentence: what the file holds. Then a blank ` *` line and as
  much explanation as a newcomer needs: how the parts fit, the EPICS
  equivalent, where to read further (`docs/SPVA.md`).
- A source file that implements a header may repeat the header's brief and
  say `Implements PVAUDP.h.`
- `@author` and `@date` are kept where the file had them. They are not
  required, and code by any author follows the same rules.

## Classes, structs and enums

```cpp
/**
 * @brief The queue between record processing and one monitor's sender.
 *
 * Updates are added by the record's task and taken by the sender in order.
 * When the client has no free queue slot the changed bits are merged into the
 * pending update, so the newest value always gets through.
 */
class MonitorOutbox
```

## Functions

Document a function once: at its declaration in the header when it has one
(the public API), otherwise at its definition (file-local helpers,
`static` functions, inline functions in a class). Doxygen joins the two.

```cpp
/**
 * @brief A client's search: answer with the names this IOC has, one reply per
 *        search, to the address the client asked for.
 *
 * "tls" is answered (and preferred) when this server has a TLS listener. A
 * search with no names (pvlist) is answered only when a reply is required.
 *
 * @param packet      the whole datagram, header included
 * @param len         its length in bytes
 * @param ip          the sender's IPv4 address, dotted
 * @param sourcePort  the sender's UDP port
 * @note Runs on the UDP task.
 */
void onSearchRequest(const uint8_t* packet, size_t len, const char* ip,
                     uint16_t sourcePort);
```

- `@brief` says what the function does, as one sentence.
- `@param` and `@return` are written when the names and types do not already
  say it: units, ranges, who owns a pointer, what false or -1 means. A getter
  such as `uint16_t tcpPort() const` needs only its `@brief`.
- Say which task or context a function runs in, which lock it takes or
  expects, and whether it may be called from an interrupt handler.
- Give the EPICS name when there is one (`dbLoadRecords`, `scanIoRequest`,
  the record field, the pvAccess message).

## Members and values

```cpp
uint16_t tcpPort_ = 5075;                ///< the TCP port served
pva::osal::Atomic<bool> tlsReady_{false}; ///< TLS listener up, own certificate GOOD
```

A longer explanation goes above the member as a `/** ... */` block.

## Inside function bodies

Plain `//` comments, one per step that is not obvious:

```cpp
    // A search with no names is a pvlist: answer it only when the client
    // asked for a reply.
```

## Writing Doxygen text

- One sentence per idea. Plain words, no jargon that the next sentence does
  not explain.
- Put code, field names and file names in backticks: `` `EPICS_PVA_ADDR_LIST` ``,
  `` `std::vector<int>` ``. Inside backticks nothing needs escaping.
- Outside backticks Doxygen reads `<word>` as an HTML tag, `@word` and
  `\word` as commands, and `#name` as a link. Write `\<`, `\@`, `\\`
  when the character itself is meant.
- Lines up to 80 characters.
- Commands in use: `@file`, `@brief`, `@param`, `@return`, `@retval`,
  `@note`, `@warning`, `@see`, `@pre`, `@post`, `@date`, `@author`.

## Versions

A change of comments only does not change any version number: the code, the
binaries and the behaviour are the same.

## Checklist for a change

1. `make check-comments`: nothing new is missing.
2. `make docs-api`: no new lines in `doxygen-warnings.log` for the files
   changed.
3. New functions, classes and files follow the examples above.
