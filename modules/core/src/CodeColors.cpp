#include "treemd/core/CodeColors.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <sstream>
#include <utility>

#include "treemd/core/utils/Utils.hpp"

namespace treemd::core::code
{
    using namespace treemd::core::utils;

    namespace
    {
        using Words = std::set<std::string, std::less<>>;

        Words words(const char* list)
        {
            Words result;
            std::istringstream in(list);
            for (std::string word; in >> word;)
                result.insert(word);
            return result;
        }

        enum class Form
        {
            Program, ///< words, strings, comments
            Markup,  ///< HTML and XML
            Diff
        };
        struct Language
        {
            Form form = Form::Program;
            Words keywords, types;
            std::vector<std::string> lineComments;
            std::vector<std::pair<std::string, std::string>> blockComments;
            std::string quotes = "\"'";     ///< each begins a string that ends at the same sign
            std::string longQuotes;         ///< of these, those that may go over lines
            bool tripleQuotes = false;      ///< """ and '''
            bool rawStrings = false;        ///< R"x( )x" of C++
            bool hashDirectives = false;    ///< # at the beginning of a line, as in C
            bool decorators = false;        ///< @name
            bool shellVariables = false;    ///< $name and ${name}
            bool ignoreCase = false;
            bool keys = false;              ///< a word or a string before ":" (or "=") is a name
            std::string keySigns = ":";
            std::string wordSigns;          ///< that belong to a word beside letters, digits and "_"
            bool lifetimes = false;         ///< 'a of Rust is no string
        };

        const std::map<std::string, Language, std::less<>>& languages()
        {
            static const auto all = [] {
                std::map<std::string, Language, std::less<>> made;
                const std::vector<std::pair<std::string, std::string>> slashStar{{"/*", "*/"}};

                Language c;
                c.keywords = words("auto break case const continue default do else enum extern for goto if inline register restrict return sizeof static struct switch typedef union volatile while _Generic _Static_assert "
                                   "static_assert alignas alignof constexpr nullptr thread_local typeof");
                c.types = words("void char short int long float double signed unsigned bool _Bool size_t ssize_t ptrdiff_t int8_t int16_t int32_t int64_t uint8_t uint16_t uint32_t uint64_t intptr_t uintptr_t FILE NULL true false");
                c.lineComments = {"//"};
                c.blockComments = slashStar;
                c.hashDirectives = true;
                made["c"] = c;

                Language cpp = c;
                cpp.keywords.merge(words("and and_eq asm bitand bitor catch class co_await co_return co_yield compl concept const_cast consteval constinit decltype delete dynamic_cast explicit export final friend import module "
                                         "mutable namespace new noexcept not not_eq operator or or_eq override private protected public reinterpret_cast requires static_cast template this throw try typeid typename using virtual xor xor_eq"));
                cpp.types.merge(words("wchar_t char8_t char16_t char32_t string string_view vector array map set unordered_map unordered_set optional variant pair tuple unique_ptr shared_ptr weak_ptr function span list deque"));
                cpp.rawStrings = true;
                made["cpp"] = cpp;

                Language java;
                java.keywords = words("abstract assert break case catch class const continue default do else enum exports extends final finally for goto if implements import instanceof interface module native new non-sealed package "
                                      "permits private protected public record requires return sealed static strictfp super switch synchronized this throw throws transient try var volatile while yield");
                java.types = words("boolean byte char double float int long short void true false null String Object Integer Long Double Boolean List Map Set Optional");
                java.lineComments = {"//"};
                java.blockComments = slashStar;
                java.decorators = java.tripleQuotes = true;
                made["java"] = java;

                Language kotlin = java;
                kotlin.keywords = words("abstract annotation as break by catch class companion const constructor continue crossinline data do else enum expect external final finally for fun get if import in infix init inline "
                                        "inner interface internal is lateinit noinline object open operator out override package private protected public reified return sealed set super suspend tailrec this throw try typealias val var vararg when where while");
                kotlin.types = words("Any Array Boolean Byte Char Double Float Int List Long Map MutableList MutableMap Nothing Set Short String Unit true false null");
                made["kotlin"] = kotlin;

                Language cs;
                cs.keywords = words("abstract as async await base break case catch checked class const continue default delegate do else enum event explicit extern finally fixed for foreach get goto if implicit in init interface "
                                    "internal is lock namespace new operator out override params partial private protected public readonly record ref required return sealed set sizeof stackalloc static struct switch this throw try typeof "
                                    "unchecked unsafe using var virtual volatile when where while with yield");
                cs.types = words("bool byte char decimal double dynamic float int long nint nuint object sbyte short string uint ulong ushort void true false null List Dictionary Task");
                cs.lineComments = {"//"};
                cs.blockComments = slashStar;
                cs.hashDirectives = cs.tripleQuotes = true;
                made["csharp"] = cs;

                Language js;
                js.keywords = words("async await break case catch class const continue debugger default delete do else export extends finally for from function get if import in instanceof let new of return set static super switch this "
                                    "throw try typeof var void while with yield");
                js.types = words("true false null undefined NaN Infinity Array Boolean Date Error JSON Map Math Number Object Promise RegExp Set String Symbol console document window");
                js.lineComments = {"//"};
                js.blockComments = slashStar;
                js.quotes = "\"'`";
                js.longQuotes = "`";
                js.decorators = true;
                js.wordSigns = "$";
                made["javascript"] = js;
                Language ts = js;
                ts.keywords.merge(words("abstract as asserts declare enum implements infer interface is keyof module namespace override private protected public readonly satisfies type unique"));
                ts.types.merge(words("any bigint boolean never number object string symbol unknown Record Partial Readonly"));
                made["typescript"] = ts;

                Language go;
                go.keywords = words("break case chan const continue default defer else fallthrough for func go goto if import interface map package range return select struct switch type var");
                go.types = words("any bool byte comparable complex64 complex128 error float32 float64 int int8 int16 int32 int64 rune string uint uint8 uint16 uint32 uint64 uintptr true false nil iota append cap close copy delete len make "
                                 "max min new panic print println recover");
                go.lineComments = {"//"};
                go.blockComments = slashStar;
                go.quotes = "\"'`";
                go.longQuotes = "`";
                made["go"] = go;

                Language rust;
                rust.keywords = words("as async await break const continue crate dyn else enum extern fn for if impl in let loop match mod move mut pub ref return self Self static struct super trait type union unsafe use where while");
                rust.types = words("bool char f32 f64 i8 i16 i32 i64 i128 isize str u8 u16 u32 u64 u128 usize true false String Vec Option Some None Result Ok Err Box Rc Arc HashMap HashSet");
                rust.lineComments = {"//"};
                rust.blockComments = slashStar;
                rust.longQuotes = "\"";
                rust.lifetimes = true;
                rust.hashDirectives = true;
                made["rust"] = rust;

                Language swift = kotlin;
                swift.keywords = words("actor any as associatedtype async await break case catch class continue default defer deinit do else enum extension fallthrough fileprivate final for func get guard if import in indirect init inout "
                                       "internal is isolated lazy let mutating nonisolated open operator override private protocol public repeat rethrows return self Self set some static struct subscript super switch throw throws try typealias var weak where while");
                swift.types = words("Any Array Bool Character Dictionary Double Float Int Optional Set String UInt Void true false nil");
                swift.hashDirectives = true;
                made["swift"] = swift;

                Language php = js;
                php.keywords = words("abstract and array as break callable case catch class clone const continue declare default do echo else elseif empty enddeclare endfor endforeach endif endswitch endwhile enum extends final finally fn "
                                     "for foreach function global goto if implements include include_once instanceof insteadof interface isset list match namespace new or print private protected public readonly require require_once "
                                     "return static switch throw trait try unset use var while xor yield");
                php.types = words("bool float int iterable mixed object string void true false null self parent");
                php.lineComments = {"//", "#"};
                php.decorators = false;
                php.shellVariables = true;
                php.wordSigns.clear();
                php.longQuotes = "\"'";
                made["php"] = php;

                Language python;
                python.keywords = words("and as assert async await break case class continue def del elif else except finally for from global if import in is lambda match nonlocal not or pass raise return try while with yield");
                python.types = words("True False None self cls bool bytes dict float frozenset int list object set str tuple type enumerate filter input isinstance len map max min open print range reversed sorted sum super zip Exception");
                python.lineComments = {"#"};
                python.tripleQuotes = python.decorators = true;
                made["python"] = python;

                Language ruby;
                ruby.keywords = words("alias and begin break case class def defined? do else elsif end ensure for if in module next not or redo rescue retry return super then undef unless until when while yield require require_relative "
                                      "attr_accessor attr_reader attr_writer include extend private protected public raise lambda proc");
                ruby.types = words("true false nil self puts print p Array Hash String Integer Float Symbol");
                ruby.lineComments = {"#"};
                ruby.blockComments = {{"=begin", "=end"}};
                ruby.wordSigns = "?!";
                made["ruby"] = ruby;

                Language lua;
                lua.keywords = words("and break do else elseif end for function goto if in local not or repeat return then until while");
                lua.types = words("true false nil print pairs ipairs require table string math io os type tostring tonumber self");
                lua.blockComments = {{"--[[", "]]"}};
                lua.lineComments = {"--"};
                made["lua"] = lua;

                Language perl = php;
                perl.keywords = words("and cmp continue do else elsif eq for foreach ge given gt if last le lt my ne next no or our package redo require return sub unless until use when while xor");
                perl.types = words("print printf say push pop shift unshift split join keys values each defined die open close chomp length map grep sort scalar ref bless");
                perl.lineComments = {"#"};
                perl.blockComments = {{"=pod", "=cut"}};
                made["perl"] = perl;

                Language shell;
                shell.keywords = words("if then else elif fi for while until do done case esac in function select time return exit break continue local export readonly declare typeset unset shift trap source alias");
                shell.types = words("echo printf read cd pwd ls cp mv rm mkdir rmdir cat grep sed awk find sort uniq cut head tail tr wc xargs tee touch chmod chown ln sudo apt git make cmake curl wget tar ssh scp test true false set eval exec kill "
                                    "sleep env which docker python3 python npm node");
                shell.lineComments = {"#"};
                shell.longQuotes = "\"'";
                shell.shellVariables = true;
                shell.wordSigns = "-";
                made["shell"] = shell;

                Language powershell = shell;
                powershell.keywords = words("begin break catch class continue data do dynamicparam else elseif end enum exit filter finally for foreach from function if in param process return switch throw trap try until using while");
                powershell.types = words("write-host write-output get-childitem get-content set-content get-item new-item remove-item copy-item move-item select-object where-object foreach-object sort-object get-process");
                powershell.blockComments = {{"<#", "#>"}};
                powershell.ignoreCase = true;
                made["powershell"] = powershell;

                Language batch;
                batch.keywords = words("call do echo else endlocal exit exist for goto if in not pause rem set setlocal shift start title errorlevel defined");
                batch.types = words("cd cls copy del dir md mkdir move rd ren rmdir type xcopy where");
                batch.lineComments = {"::"};
                batch.quotes = "\"";
                batch.ignoreCase = true;
                made["batch"] = batch;

                Language sql;
                sql.keywords = words("add all alter and as asc begin between by cascade case check collate column commit conflict constraint create cross database default delete desc distinct do drop else end escape except exists explain "
                                     "foreign from full group having if in index inner insert intersect into is join key left like limit natural not nothing null offset on or order outer over partition pragma primary recursive references "
                                     "replace returning right rollback row rows select set table then to transaction trigger union unique update using vacuum values view when where window with without");
                sql.types = words("bigint binary blob boolean char date datetime decimal double float int integer json numeric real serial smallint text time timestamp uuid varchar count sum avg min max coalesce length lower upper round "
                                  "substr trim true false now");
                sql.lineComments = {"--"};
                sql.blockComments = slashStar;
                sql.longQuotes = "'";
                sql.ignoreCase = true;
                made["sql"] = sql;

                Language css;
                css.keywords = words("important media import keyframes supports font-face root hover focus active before after first-child last-child not nth-child");
                css.blockComments = slashStar;
                css.decorators = css.keys = true;
                css.wordSigns = "-";
                made["css"] = css;

                Language json;
                json.types = words("true false null");
                json.lineComments = {"//"}; // some allow them
                json.blockComments = slashStar;
                json.quotes = "\"";
                json.keys = true;
                made["json"] = json;

                Language yaml;
                yaml.types = words("true false null yes no on off");
                yaml.lineComments = {"#"};
                yaml.keys = true;
                yaml.wordSigns = "-.";
                made["yaml"] = yaml;

                Language ini;
                ini.types = words("true false yes no on off");
                ini.lineComments = {"#", ";"};
                ini.keys = ini.tripleQuotes = true;
                ini.keySigns = "=";
                ini.wordSigns = "-.";
                made["ini"] = ini;

                Language cmake;
                cmake.keywords = words("if elseif else endif foreach endforeach while endwhile function endfunction macro endmacro return include set unset option project add_executable add_library add_subdirectory add_custom_command "
                                       "add_custom_target add_test enable_testing find_package find_library find_path target_link_libraries target_include_directories target_compile_definitions target_compile_options target_sources "
                                       "set_target_properties install message cmake_minimum_required configure_file file list string get_filename_component execute_process");
                cmake.types = words("PUBLIC PRIVATE INTERFACE STATIC SHARED REQUIRED ON OFF TRUE FALSE AND OR NOT STREQUAL MATCHES EXISTS TARGET DEFINED VERSION CACHE");
                cmake.lineComments = {"#"};
                cmake.quotes = "\"";
                cmake.longQuotes = "\"";
                cmake.shellVariables = true;
                made["cmake"] = cmake;

                Language make = shell;
                make.keywords = words("ifeq ifneq ifdef ifndef else endif include define endef export override");
                make.keys = true;
                made["makefile"] = make;

                Language docker = shell;
                docker.keywords = words("FROM AS RUN CMD LABEL EXPOSE ENV ADD COPY ENTRYPOINT VOLUME USER WORKDIR ARG ONBUILD STOPSIGNAL HEALTHCHECK SHELL");
                made["dockerfile"] = docker;

                Language haskell;
                haskell.keywords = words("case class data default deriving do else foreign if import in infix infixl infixr instance let module newtype of then type where");
                haskell.types = words("Int Integer Float Double Char String Bool Maybe Either IO True False Just Nothing Left Right");
                haskell.lineComments = {"--"};
                haskell.blockComments = {{"{-", "-}"}};
                haskell.quotes = "\"";
                haskell.wordSigns = "'";
                made["haskell"] = haskell;

                Language pascal;
                pascal.keywords = words("and array begin case class const constructor destructor div do downto else end except finally for function goto if implementation in inherited interface mod nil not object of or packed procedure "
                                        "program property raise record repeat set shl shr then to try type unit until uses var while with xor");
                pascal.types = words("boolean byte char double extended integer int64 longint real shortint single string word true false write writeln read readln");
                pascal.lineComments = {"//"};
                pascal.blockComments = {{"{", "}"}, {"(*", "*)"}};
                pascal.quotes = "'";
                pascal.ignoreCase = true;
                made["pascal"] = pascal;

                Language r;
                r.keywords = words("break else for function if in next repeat return while library require");
                r.types = words("TRUE FALSE NULL NA NaN Inf c data.frame factor length list matrix mean print paste sum vector");
                r.lineComments = {"#"};
                r.wordSigns = ".";
                made["r"] = r;

                Language glsl = c;
                glsl.keywords.merge(words("attribute buffer discard flat highp in inout layout lowp mediump out precision shared smooth uniform varying"));
                glsl.types.merge(words("vec2 vec3 vec4 ivec2 ivec3 ivec4 uvec2 uvec3 uvec4 mat2 mat3 mat4 sampler2D sampler3D samplerCube uint"));
                made["glsl"] = glsl;

                Language assembly;
                assembly.keywords = words("mov lea add sub mul imul div idiv inc dec and or xor not neg shl shr sar cmp test jmp je jne jz jnz jg jge jl jle ja jae jb jbe call ret push pop nop int syscall section global extern db dw dd dq resb");
                assembly.types = words("rax rbx rcx rdx rsi rdi rbp rsp r8 r9 r10 r11 r12 r13 r14 r15 eax ebx ecx edx esi edi ebp esp ax bx cx dx al ah bl bh cl ch dl dh xmm0 xmm1 xmm2 xmm3");
                assembly.lineComments = {";", "#"};
                assembly.ignoreCase = true;
                made["assembly"] = assembly;

                Language markup;
                markup.form = Form::Markup;
                markup.blockComments = {{"<!--", "-->"}};
                made["html"] = markup;
                Language diff;
                diff.form = Form::Diff;
                made["diff"] = diff;
                return made;
            }();
            return all;
        }

        const std::map<std::string, std::string, std::less<>> OTHER_NAMES = {
            {"c++", "cpp"}, {"cxx", "cpp"}, {"cc", "cpp"}, {"hpp", "cpp"}, {"hxx", "cpp"}, {"h", "c"}, {"cs", "csharp"}, {"c#", "csharp"}, {"js", "javascript"}, {"jsx", "javascript"}, {"mjs", "javascript"}, {"node", "javascript"},
            {"ts", "typescript"}, {"tsx", "typescript"}, {"golang", "go"}, {"rs", "rust"}, {"py", "python"}, {"python3", "python"}, {"rb", "ruby"}, {"pl", "perl"}, {"kt", "kotlin"}, {"sh", "shell"}, {"bash", "shell"}, {"zsh", "shell"},
            {"console", "shell"}, {"ps1", "powershell"}, {"pwsh", "powershell"}, {"bat", "batch"}, {"cmd", "batch"}, {"sqlite", "sql"}, {"mysql", "sql"}, {"postgresql", "sql"}, {"postgres", "sql"}, {"plsql", "sql"}, {"scss", "css"},
            {"less", "css"}, {"json5", "json"}, {"jsonc", "json"}, {"yml", "yaml"}, {"toml", "ini"}, {"cfg", "ini"}, {"conf", "ini"}, {"properties", "ini"}, {"make", "makefile"}, {"docker", "dockerfile"}, {"hs", "haskell"},
            {"delphi", "pascal"}, {"hlsl", "glsl"}, {"asm", "assembly"}, {"nasm", "assembly"}, {"xml", "html"}, {"svg", "html"}, {"xhtml", "html"}, {"fxml", "html"}, {"patch", "diff"}};

        bool isLetter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || static_cast<unsigned char>(c) >= 0x80; }
        bool isDigit(char c) { return c >= '0' && c <= '9'; }

        /// Collects the pieces; two of the same kind that follow each other become one.
        class Pieces
        {
        public:
            void add(std::size_t begin, std::size_t end, Kind kind)
            {
                if (begin >= end)
                    return;
                if (begin > at_)
                    put(at_, begin, Kind::Plain);
                put(begin, end, kind);
            }
            std::vector<Piece> finish(std::size_t size)
            {
                if (at_ < size)
                    put(at_, size, Kind::Plain);
                return std::move(pieces_);
            }

        private:
            void put(std::size_t begin, std::size_t end, Kind kind)
            {
                if (!pieces_.empty() && pieces_.back().kind == kind)
                    pieces_.back().end = end;
                else
                    pieces_.push_back({begin, end, kind});
                at_ = end;
            }
            std::vector<Piece> pieces_;
            std::size_t at_ = 0;
        };

        std::size_t endOfLine(std::string_view text, std::size_t at) { return std::min(text.find('\n', at), text.size()); }
        std::size_t behind(std::string_view text, std::size_t from, std::string_view end)
        {
            const auto found = text.find(end, from);
            return found == std::string_view::npos ? text.size() : found + end.size();
        }

        void diff(std::string_view text, Pieces& pieces)
        {
            for (std::size_t at = 0; at < text.size();)
            {
                const std::size_t end = endOfLine(text, at);
                const std::string_view line = text.substr(at, end - at);
                if (startsWith(line, "+++") || startsWith(line, "---") || startsWith(line, "diff ") || startsWith(line, "index "))
                    pieces.add(at, end, Kind::Keyword);
                else if (startsWith(line, "@@"))
                    pieces.add(at, end, Kind::Directive);
                else if (startsWith(line, "+"))
                    pieces.add(at, end, Kind::Added);
                else if (startsWith(line, "-"))
                    pieces.add(at, end, Kind::Removed);
                at = end + 1;
            }
        }

        void markup(std::string_view text, Pieces& pieces)
        {
            for (std::size_t at = 0; (at = std::min(text.find_first_of("<&", at), text.size())) < text.size();)
            {
                if (text[at] == '&')
                {
                    std::size_t end = at + 1;
                    while (end < text.size() && (isLetter(text[end]) || isDigit(text[end]) || text[end] == '#'))
                        ++end;
                    if (end < text.size() && text[end] == ';')
                        pieces.add(at, end + 1, Kind::Directive);
                    at = end;
                    continue;
                }
                if (text.compare(at, 4, "<!--") == 0)
                {
                    const std::size_t end = behind(text, at + 4, "-->");
                    pieces.add(at, end, Kind::Comment);
                    at = end;
                    continue;
                }
                std::size_t end = at + 1;
                while (end < text.size() && (text[end] == '/' || text[end] == '?' || text[end] == '!'))
                    ++end;
                if (end >= text.size() || !isLetter(text[end]))
                {
                    ++at;
                    continue;
                }
                while (end < text.size() && (isLetter(text[end]) || isDigit(text[end]) || text[end] == '-' || text[end] == ':' || text[end] == '.'))
                    ++end;
                pieces.add(at, end, Kind::Keyword);
                // The attributes.
                for (at = end; at < text.size() && text[at] != '>';)
                {
                    if (text[at] == '"' || text[at] == '\'')
                    {
                        const std::size_t close = behind(text, at + 1, text.substr(at, 1));
                        pieces.add(at, close, Kind::String);
                        at = close;
                    }
                    else if (isLetter(text[at]))
                    {
                        const std::size_t begin = at;
                        while (at < text.size() && (isLetter(text[at]) || isDigit(text[at]) || text[at] == '-' || text[at] == ':'))
                            ++at;
                        pieces.add(begin, at, Kind::Name);
                    }
                    else
                        ++at;
                }
                if (at < text.size())
                {
                    const std::size_t begin = at > 0 && (text[at - 1] == '/' || text[at - 1] == '?') ? at - 1 : at;
                    pieces.add(begin, at + 1, Kind::Keyword);
                    ++at;
                }
            }
        }

        void program(std::string_view text, const Language& language, Pieces& pieces)
        {
            bool lineBegins = true; // nothing but blanks since the line began
            const auto isWordSign = [&](char c) { return isLetter(c) || isDigit(c) || language.wordSigns.find(c) != std::string::npos; };
            // Whether what ends at @p end is a key: only blanks between it and the sign, and "::" is no such sign.
            const auto isKey = [&](std::size_t end) {
                while (end < text.size() && (text[end] == ' ' || text[end] == '\t'))
                    ++end;
                return end < text.size() && language.keySigns.find(text[end]) != std::string::npos && (end + 1 >= text.size() || text[end + 1] != text[end]);
            };
            for (std::size_t at = 0; at < text.size();)
            {
                const char c = text[at];
                if (c == '\n')
                {
                    lineBegins = true;
                    ++at;
                    continue;
                }
                if (c == ' ' || c == '\t' || c == '\r')
                {
                    ++at;
                    continue;
                }
                const bool first = std::exchange(lineBegins, false);

                std::size_t end = 0;
                for (const auto& [open, close] : language.blockComments)
                    if (text.compare(at, open.size(), open) == 0 && (isLetter(open[0]) || open[0] != '=' || first))
                    {
                        end = behind(text, at + open.size(), close);
                        break;
                    }
                if (end == 0)
                    for (const auto& mark : language.lineComments)
                        // "#" inside of a word, as in "$#" or "a#b", begins no comment.
                        if (text.compare(at, mark.size(), mark) == 0 && (mark != "#" || at == 0 || text[at - 1] == ' ' || text[at - 1] == '\t' || text[at - 1] == '\n' || text[at - 1] == ';' || text[at - 1] == ')'))
                        {
                            end = endOfLine(text, at);
                            break;
                        }
                if (end != 0)
                {
                    pieces.add(at, end, Kind::Comment);
                    at = end;
                    continue;
                }

                if (c == '#' && first && language.hashDirectives)
                {
                    // The word only; what follows may be a string or a comment. "#include <x>" takes the name with it.
                    end = at + 1;
                    while (end < text.size() && (text[end] == ' ' || text[end] == '\t'))
                        ++end;
                    while (end < text.size() && isLetter(text[end]))
                        ++end;
                    const bool include = text.substr(at, end - at).find("include") != std::string_view::npos;
                    pieces.add(at, end, Kind::Directive);
                    at = end;
                    if (include)
                    {
                        while (at < text.size() && text[at] == ' ')
                            ++at;
                        if (at < text.size() && text[at] == '<')
                        {
                            end = std::min(endOfLine(text, at), behind(text, at, ">"));
                            pieces.add(at, end, Kind::String);
                            at = end;
                        }
                    }
                    continue;
                }
                if (language.rawStrings && c == 'R' && at + 1 < text.size() && text[at + 1] == '"')
                {
                    const auto open = text.find('(', at);
                    if (open != std::string_view::npos && open - at <= 18)
                    {
                        end = behind(text, open, ")" + std::string(text.substr(at + 2, open - at - 2)) + "\"");
                        pieces.add(at, end, Kind::String);
                        at = end;
                        continue;
                    }
                }
                if (language.lifetimes && c == '\'' && at + 1 < text.size() && isLetter(text[at + 1]) && (at + 2 >= text.size() || text[at + 2] != '\'') && static_cast<unsigned char>(text[at + 1]) < 0x80)
                {
                    end = at + 1;
                    while (end < text.size() && (isLetter(text[end]) || isDigit(text[end])))
                        ++end;
                    pieces.add(at, end, Kind::Directive);
                    at = end;
                    continue;
                }
                if (language.quotes.find(c) != std::string::npos)
                {
                    const std::string three(3, c);
                    if (language.tripleQuotes && text.compare(at, 3, three) == 0)
                        end = behind(text, at + 3, three);
                    else
                    {
                        const bool lines = language.longQuotes.find(c) != std::string::npos;
                        for (end = at + 1; end < text.size() && text[end] != c && (lines || text[end] != '\n'); ++end)
                            if (text[end] == '\\' && end + 1 < text.size())
                                ++end;
                        if (end < text.size() && text[end] == c)
                            ++end;
                    }
                    end = std::min(end, text.size());
                    pieces.add(at, end, language.keys && isKey(end) ? Kind::Name : Kind::String);
                    at = end;
                    continue;
                }
                if (language.shellVariables && c == '$' && at + 1 < text.size())
                {
                    end = at + 1;
                    if (text[end] == '{')
                        end = std::min(endOfLine(text, at), behind(text, at, "}"));
                    else if (isLetter(text[end]))
                        while (end < text.size() && (isLetter(text[end]) || isDigit(text[end])))
                            ++end;
                    else if (text[end] != '(' && text[end] != '"' && text[end] != '\'' && text[end] != '\n')
                        ++end;
                    if (end > at + 1)
                        pieces.add(at, end, Kind::Directive);
                    at = end;
                    continue;
                }
                if (language.decorators && c == '@' && at + 1 < text.size() && isLetter(text[at + 1]))
                {
                    end = at + 1;
                    while (end < text.size() && (isWordSign(text[end]) || text[end] == '.'))
                        ++end;
                    pieces.add(at, end, Kind::Directive);
                    at = end;
                    continue;
                }
                if (isDigit(c) || (c == '.' && at + 1 < text.size() && isDigit(text[at + 1])))
                {
                    for (end = at + 1; end < text.size() && (isDigit(text[end]) || isLetter(text[end]) || text[end] == '.' || (text[end] == '\'' && end + 1 < text.size() && isDigit(text[end + 1])) ||
                                                             ((text[end] == '+' || text[end] == '-') && (text[end - 1] == 'e' || text[end - 1] == 'E') && text.substr(at, 2) != "0x"));)
                        ++end;
                    pieces.add(at, end, Kind::Number);
                    at = end;
                    continue;
                }
                if (isLetter(c))
                {
                    for (end = at + 1; end < text.size() && isWordSign(text[end]);)
                        ++end;
                    const std::string word = language.ignoreCase ? foldCase(text.substr(at, end - at)) : std::string(text.substr(at, end - at));
                    if (language.keys && isKey(end))
                        pieces.add(at, end, Kind::Name);
                    else if (language.keywords.contains(word))
                        pieces.add(at, end, Kind::Keyword);
                    else if (language.types.contains(word))
                        pieces.add(at, end, Kind::Type);
                    at = end;
                    continue;
                }
                ++at;
            }
        }
    }

    std::string languageOf(std::string_view info)
    {
        std::string name = foldCase(trim(info));
        // "{.cpp}" and "cpp {numbers}" are seen too.
        while (!name.empty() && (name.front() == '{' || name.front() == '.'))
            name.erase(name.begin());
        name = name.substr(0, name.find_first_of(" \t,{}:"));
        const auto other = OTHER_NAMES.find(name);
        return other == OTHER_NAMES.end() ? name : other->second;
    }

    bool isKnown(const std::string& language) { return languages().contains(language); }

    std::vector<Piece> colour(std::string_view text, const std::string& language)
    {
        Pieces pieces;
        if (const auto known = languages().find(language); known != languages().end())
            switch (known->second.form)
            {
            case Form::Program: program(text, known->second, pieces); break;
            case Form::Markup: markup(text, pieces); break;
            case Form::Diff: diff(text, pieces); break;
            }
        return pieces.finish(text.size());
    }
}
