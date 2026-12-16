#pragma once
#ifndef LIBERTYVR_VR_LUA_VM_H
#define LIBERTYVR_VR_LUA_VM_H

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

// Portable, zero-dependency, sandboxed Lua-compatible scripting VM in pure C++17.
// Compiles identically on Windows (MinGW/Clang/MSVC), Linux, and Android ARM64 NDK
// with zero setjmp/longjmp UB, full table/closure/control-flow support, standard
// math/string/table libraries, and a hard per-tick instruction budget watchdog so
// buggy user scripts can never freeze a VR headset.
namespace VrLuaVm {

struct Value;
struct Table;
struct Closure;
class Vm;

using NativeFn = std::function<std::vector<Value>(Vm &, const std::vector<Value> &)>;

struct Value {
	enum class Type : uint8_t { Nil, Bool, Number, String, Table, Native, Closure };

	Type type = Type::Nil;
	bool b = false;
	double num = 0.0;
	std::string str;
	std::shared_ptr<Table> tbl;
	NativeFn native;
	std::shared_ptr<Closure> closure;

	static Value Nil() { return Value{}; }
	static Value Bool(bool v) { Value r; r.type = Type::Bool; r.b = v; return r; }
	static Value Number(double v) { Value r; r.type = Type::Number; r.num = v; return r; }
	static Value String(std::string v) { Value r; r.type = Type::String; r.str = std::move(v); return r; }
	static Value MakeTable(std::shared_ptr<Table> t) { Value r; r.type = Type::Table; r.tbl = std::move(t); return r; }
	static Value MakeNative(NativeFn fn) { Value r; r.type = Type::Native; r.native = std::move(fn); return r; }
	static Value MakeClosure(std::shared_ptr<Closure> c) { Value r; r.type = Type::Closure; r.closure = std::move(c); return r; }

	bool IsTruthy() const
	{
		if(type == Type::Nil) return false;
		if(type == Type::Bool) return b;
		return true;
	}

	double AsNumber(double fallback = 0.0) const
	{
		if(type == Type::Number) return num;
		if(type == Type::String){
			char *end = nullptr;
			const double v = std::strtod(str.c_str(), &end);
			if(end != str.c_str()) return v;
		}
		return fallback;
	}

	std::string ToString() const
	{
		switch(type){
		case Type::Nil: return "nil";
		case Type::Bool: return b ? "true" : "false";
		case Type::Number: {
			char buf[64];
			if(std::isfinite(num) && std::floor(num) == num && std::fabs(num) < 1e15)
				std::snprintf(buf, sizeof(buf), "%.0f", num);
			else
				std::snprintf(buf, sizeof(buf), "%.10g", num);
			return buf;
		}
		case Type::String: return str;
		case Type::Table: return "table";
		case Type::Native:
		case Type::Closure: return "function";
		}
		return "nil";
	}

	const char *TypeName() const
	{
		switch(type){
		case Type::Nil: return "nil";
		case Type::Bool: return "boolean";
		case Type::Number: return "number";
		case Type::String: return "string";
		case Type::Table: return "table";
		case Type::Native:
		case Type::Closure: return "function";
		}
		return "nil";
	}

	bool Equals(const Value &o) const
	{
		if(type != o.type) return false;
		switch(type){
		case Type::Nil: return true;
		case Type::Bool: return b == o.b;
		case Type::Number: return num == o.num;
		case Type::String: return str == o.str;
		case Type::Table: return tbl.get() == o.tbl.get();
		case Type::Closure: return closure.get() == o.closure.get();
		case Type::Native: return false;
		}
		return false;
	}
};

struct Table {
	std::map<int64_t, Value> intEntries;
	std::map<std::string, Value> strEntries;

	Value Get(const Value &k) const
	{
		if(k.type == Value::Type::Number){
			auto it = intEntries.find(static_cast<int64_t>(k.num));
			return it != intEntries.end() ? it->second : Value::Nil();
		}
		if(k.type == Value::Type::String){
			auto it = strEntries.find(k.str);
			return it != strEntries.end() ? it->second : Value::Nil();
		}
		return Value::Nil();
	}

	void Set(const Value &k, const Value &v)
	{
		if(k.type == Value::Type::Number){
			const int64_t ik = static_cast<int64_t>(k.num);
			if(v.type == Value::Type::Nil) intEntries.erase(ik);
			else intEntries[ik] = v;
		}else if(k.type == Value::Type::String){
			if(v.type == Value::Type::Nil) strEntries.erase(k.str);
			else strEntries[k.str] = v;
		}
	}

	void SetField(const std::string &name, const Value &v)
	{
		if(v.type == Value::Type::Nil) strEntries.erase(name);
		else strEntries[name] = v;
	}

	Value GetField(const std::string &name) const
	{
		auto it = strEntries.find(name);
		return it != strEntries.end() ? it->second : Value::Nil();
	}

	int64_t SequenceLength() const
	{
		int64_t n = 0;
		while(intEntries.find(n + 1) != intEntries.end())
			++n;
		return n;
	}
};

namespace detail {

enum class TokKind : uint8_t {
	Eof, Ident, Number, String,
	KwAnd, KwBreak, KwDo, KwElse, KwElseIf, KwEnd, KwFalse, KwFor,
	KwFunction, KwIf, KwIn, KwLocal, KwNil, KwNot, KwOr, KwRepeat,
	KwReturn, KwThen, KwTrue, KwUntil, KwWhile,
	Plus, Minus, Star, Slash, IntDiv, Percent, Caret, Hash,
	EqEq, NotEq, Lt, Le, Gt, Ge, Assign,
	LParen, RParen, LBrace, RBrace, LBracket, RBracket,
	Comma, Semi, Colon, Dot, DotDot
};

struct Token {
	TokKind kind = TokKind::Eof;
	std::string text;
	double num = 0.0;
	int line = 1;
};

inline bool Lex(const std::string &src, std::vector<Token> &out, std::string &err)
{
	out.clear();
	size_t i = 0;
	const size_t n = src.size();
	int line = 1;
	while(i < n){
		char c = src[i];
		if(c == ' ' || c == '\t' || c == '\r'){ ++i; continue; }
		if(c == '\n'){ ++line; ++i; continue; }
		// Comments: -- or --[[ ... ]]
		if(c == '-' && i + 1 < n && src[i + 1] == '-'){
			i += 2;
			if(i + 1 < n && src[i] == '[' && src[i + 1] == '['){
				i += 2;
				while(i + 1 < n && !(src[i] == ']' && src[i + 1] == ']')){
					if(src[i] == '\n') ++line;
					++i;
				}
				if(i + 1 < n) i += 2;
			}else{
				while(i < n && src[i] != '\n') ++i;
			}
			continue;
		}
		if(std::isdigit(static_cast<unsigned char>(c)) ||
		   (c == '.' && i + 1 < n && std::isdigit(static_cast<unsigned char>(src[i + 1])))){
			const size_t start = i;
			if(c == '0' && i + 1 < n && (src[i + 1] == 'x' || src[i + 1] == 'X')){
				i += 2;
				while(i < n && std::isxdigit(static_cast<unsigned char>(src[i]))) ++i;
				Token t; t.kind = TokKind::Number; t.line = line;
				t.text = src.substr(start, i - start);
				t.num = static_cast<double>(std::strtoull(t.text.c_str(), nullptr, 16));
				out.push_back(std::move(t));
				continue;
			}
			while(i < n && std::isdigit(static_cast<unsigned char>(src[i]))) ++i;
			if(i < n && src[i] == '.' && !(i + 1 < n && src[i + 1] == '.')){
				++i;
				while(i < n && std::isdigit(static_cast<unsigned char>(src[i]))) ++i;
			}
			if(i < n && (src[i] == 'e' || src[i] == 'E')){
				++i;
				if(i < n && (src[i] == '+' || src[i] == '-')) ++i;
				while(i < n && std::isdigit(static_cast<unsigned char>(src[i]))) ++i;
			}
			Token t; t.kind = TokKind::Number; t.line = line;
			t.text = src.substr(start, i - start);
			t.num = std::strtod(t.text.c_str(), nullptr);
			out.push_back(std::move(t));
			continue;
		}
		if(c == '"' || c == '\''){
			const char q = c;
			++i;
			std::string s;
			bool closed = false;
			while(i < n){
				char ch = src[i++];
				if(ch == q){ closed = true; break; }
				if(ch == '\n'){ err = "unterminated string at line " + std::to_string(line); return false; }
				if(ch == '\\' && i < n){
					char e = src[i++];
					switch(e){
					case 'n': s.push_back('\n'); break;
					case 'r': s.push_back('\r'); break;
					case 't': s.push_back('\t'); break;
					case '\\': s.push_back('\\'); break;
					case '"': s.push_back('"'); break;
					case '\'': s.push_back('\''); break;
					default: s.push_back(e); break;
					}
				}else{
					s.push_back(ch);
				}
			}
			if(!closed){ err = "unterminated string at line " + std::to_string(line); return false; }
			Token t; t.kind = TokKind::String; t.text = std::move(s); t.line = line;
			out.push_back(std::move(t));
			continue;
		}
		if(std::isalpha(static_cast<unsigned char>(c)) || c == '_'){
			const size_t start = i;
			while(i < n && (std::isalnum(static_cast<unsigned char>(src[i])) || src[i] == '_')) ++i;
			std::string id = src.substr(start, i - start);
			Token t; t.line = line; t.text = id;
			if(id == "and") t.kind = TokKind::KwAnd;
			else if(id == "break") t.kind = TokKind::KwBreak;
			else if(id == "do") t.kind = TokKind::KwDo;
			else if(id == "else") t.kind = TokKind::KwElse;
			else if(id == "elseif") t.kind = TokKind::KwElseIf;
			else if(id == "end") t.kind = TokKind::KwEnd;
			else if(id == "false") t.kind = TokKind::KwFalse;
			else if(id == "for") t.kind = TokKind::KwFor;
			else if(id == "function") t.kind = TokKind::KwFunction;
			else if(id == "if") t.kind = TokKind::KwIf;
			else if(id == "in") t.kind = TokKind::KwIn;
			else if(id == "local") t.kind = TokKind::KwLocal;
			else if(id == "nil") t.kind = TokKind::KwNil;
			else if(id == "not") t.kind = TokKind::KwNot;
			else if(id == "or") t.kind = TokKind::KwOr;
			else if(id == "repeat") t.kind = TokKind::KwRepeat;
			else if(id == "return") t.kind = TokKind::KwReturn;
			else if(id == "then") t.kind = TokKind::KwThen;
			else if(id == "true") t.kind = TokKind::KwTrue;
			else if(id == "until") t.kind = TokKind::KwUntil;
			else if(id == "while") t.kind = TokKind::KwWhile;
			else t.kind = TokKind::Ident;
			out.push_back(std::move(t));
			continue;
		}
		auto pushOp = [&](TokKind k, size_t len) {
			Token t; t.kind = k; t.line = line; out.push_back(t); i += len;
		};
		const char next = (i + 1 < n) ? src[i + 1] : '\0';
		if(c == '=' && next == '='){ pushOp(TokKind::EqEq, 2); continue; }
		if(c == '~' && next == '='){ pushOp(TokKind::NotEq, 2); continue; }
		if(c == '<' && next == '='){ pushOp(TokKind::Le, 2); continue; }
		if(c == '>' && next == '='){ pushOp(TokKind::Ge, 2); continue; }
		if(c == '/' && next == '/'){ pushOp(TokKind::IntDiv, 2); continue; }
		if(c == '.' && next == '.'){ pushOp(TokKind::DotDot, 2); continue; }
		switch(c){
		case '+': pushOp(TokKind::Plus, 1); break;
		case '-': pushOp(TokKind::Minus, 1); break;
		case '*': pushOp(TokKind::Star, 1); break;
		case '/': pushOp(TokKind::Slash, 1); break;
		case '%': pushOp(TokKind::Percent, 1); break;
		case '^': pushOp(TokKind::Caret, 1); break;
		case '#': pushOp(TokKind::Hash, 1); break;
		case '<': pushOp(TokKind::Lt, 1); break;
		case '>': pushOp(TokKind::Gt, 1); break;
		case '=': pushOp(TokKind::Assign, 1); break;
		case '(': pushOp(TokKind::LParen, 1); break;
		case ')': pushOp(TokKind::RParen, 1); break;
		case '{': pushOp(TokKind::LBrace, 1); break;
		case '}': pushOp(TokKind::RBrace, 1); break;
		case '[': pushOp(TokKind::LBracket, 1); break;
		case ']': pushOp(TokKind::RBracket, 1); break;
		case ',': pushOp(TokKind::Comma, 1); break;
		case ';': pushOp(TokKind::Semi, 1); break;
		case ':': pushOp(TokKind::Colon, 1); break;
		case '.': pushOp(TokKind::Dot, 1); break;
		default:
			err = "unexpected character at line " + std::to_string(line);
			return false;
		}
	}
	Token eof; eof.kind = TokKind::Eof; eof.line = line;
	out.push_back(eof);
	return true;
}

struct Expr;
struct Stmt;
using ExprPtr = std::shared_ptr<Expr>;
using StmtPtr = std::shared_ptr<Stmt>;

struct Expr {
	enum class Kind : uint8_t {
		Nil, Bool, Number, String, Var, Unary, Binary, Call, MethodCall,
		Index, Field, TableCtor, FuncLit
	};
	Kind kind = Kind::Nil;
	bool b = false;
	double num = 0.0;
	std::string str;
	TokKind op = TokKind::Eof;
	ExprPtr left, right;
	std::vector<ExprPtr> args;
	std::vector<std::pair<ExprPtr, ExprPtr>> tableItems; // key == nullptr -> array item
	std::vector<std::string> params;
	std::vector<StmtPtr> body;
};

struct Stmt {
	enum class Kind : uint8_t {
		LocalDecl, Assign, ExprStmt, If, While, Repeat, ForNum, ForIn, Return, Break
	};
	Kind kind = Kind::ExprStmt;
	std::vector<std::string> names;
	std::vector<ExprPtr> targets;
	std::vector<ExprPtr> exprs;
	ExprPtr cond, startExpr, endExpr, stepExpr;
	std::vector<StmtPtr> body;
	std::vector<std::pair<ExprPtr, std::vector<StmtPtr>>> branches;
	std::vector<StmtPtr> elseBody;
};

class Parser {
public:
	Parser(const std::vector<Token> &toks, std::string &err) : m_toks(toks), m_err(err) {}

	bool ParseChunk(std::vector<StmtPtr> &out)
	{
		return ParseBlock(out, { TokKind::Eof });
	}

private:
	const Token &Peek(size_t off = 0) const
	{
		const size_t idx = std::min(m_pos + off, m_toks.size() - 1);
		return m_toks[idx];
	}
	const Token &Advance()
	{
		const Token &t = Peek();
		if(m_pos + 1 < m_toks.size()) ++m_pos;
		return t;
	}
	bool Match(TokKind k) { if(Peek().kind == k){ Advance(); return true; } return false; }
	bool Expect(TokKind k, const char *msg)
	{
		if(Match(k)) return true;
		if(m_err.empty()) m_err = std::string("expected ") + msg + " at line " + std::to_string(Peek().line);
		return false;
	}
	bool Fail(const std::string &msg)
	{
		if(m_err.empty()) m_err = msg + " at line " + std::to_string(Peek().line);
		return false;
	}

	bool ParseBlock(std::vector<StmtPtr> &out, const std::vector<TokKind> &stops)
	{
		if(++m_depth > 64) return Fail("nesting too deep");
		auto isStop = [&]() {
			for(TokKind s : stops) if(Peek().kind == s) return true;
			return Peek().kind == TokKind::Eof;
		};
		while(!isStop()){
			while(Match(TokKind::Semi)){}
			if(isStop()) break;
			StmtPtr st;
			if(!ParseStmt(st)){ --m_depth; return false; }
			if(st) out.push_back(std::move(st));
		}
		--m_depth;
		return true;
	}

	bool ParseStmt(StmtPtr &out)
	{
		const TokKind k = Peek().kind;
		if(k == TokKind::KwLocal){
			Advance();
			if(Match(TokKind::KwFunction)){
				if(Peek().kind != TokKind::Ident) return Fail("expected function name");
				std::string name = Advance().text;
				ExprPtr fn = ParseFuncBody();
				if(!fn) return false;
				auto s = std::make_shared<Stmt>();
				s->kind = Stmt::Kind::LocalDecl;
				s->names.push_back(name);
				s->exprs.push_back(fn);
				out = std::move(s);
				return true;
			}
			auto s = std::make_shared<Stmt>();
			s->kind = Stmt::Kind::LocalDecl;
			do {
				if(Peek().kind != TokKind::Ident) return Fail("expected variable name");
				s->names.push_back(Advance().text);
			} while(Match(TokKind::Comma));
			if(Match(TokKind::Assign)){
				do {
					ExprPtr e = ParseExpr();
					if(!e) return false;
					s->exprs.push_back(e);
				} while(Match(TokKind::Comma));
			}
			out = std::move(s);
			return true;
		}
		if(k == TokKind::KwFunction){
			Advance();
			if(Peek().kind != TokKind::Ident) return Fail("expected function name");
			auto target = std::make_shared<Expr>();
			target->kind = Expr::Kind::Var;
			target->str = Advance().text;
			while(Match(TokKind::Dot)){
				if(Peek().kind != TokKind::Ident) return Fail("expected field name");
				auto f = std::make_shared<Expr>();
				f->kind = Expr::Kind::Field;
				f->left = target;
				f->str = Advance().text;
				target = f;
			}
			bool isMethod = false;
			if(Match(TokKind::Colon)){
				if(Peek().kind != TokKind::Ident) return Fail("expected method name");
				auto f = std::make_shared<Expr>();
				f->kind = Expr::Kind::Field;
				f->left = target;
				f->str = Advance().text;
				target = f;
				isMethod = true;
			}
			ExprPtr fn = ParseFuncBody(isMethod);
			if(!fn) return false;
			auto s = std::make_shared<Stmt>();
			s->kind = Stmt::Kind::Assign;
			s->targets.push_back(target);
			s->exprs.push_back(fn);
			out = std::move(s);
			return true;
		}
		if(k == TokKind::KwIf){
			Advance();
			auto s = std::make_shared<Stmt>();
			s->kind = Stmt::Kind::If;
			ExprPtr cond = ParseExpr();
			if(!cond || !Expect(TokKind::KwThen, "'then'")) return false;
			std::vector<StmtPtr> body;
			if(!ParseBlock(body, { TokKind::KwElseIf, TokKind::KwElse, TokKind::KwEnd })) return false;
			s->branches.push_back({ cond, std::move(body) });
			while(Match(TokKind::KwElseIf)){
				ExprPtr ec = ParseExpr();
				if(!ec || !Expect(TokKind::KwThen, "'then'")) return false;
				std::vector<StmtPtr> eb;
				if(!ParseBlock(eb, { TokKind::KwElseIf, TokKind::KwElse, TokKind::KwEnd })) return false;
				s->branches.push_back({ ec, std::move(eb) });
			}
			if(Match(TokKind::KwElse)){
				if(!ParseBlock(s->elseBody, { TokKind::KwEnd })) return false;
			}
			if(!Expect(TokKind::KwEnd, "'end'")) return false;
			out = std::move(s);
			return true;
		}
		if(k == TokKind::KwWhile){
			Advance();
			auto s = std::make_shared<Stmt>();
			s->kind = Stmt::Kind::While;
			s->cond = ParseExpr();
			if(!s->cond || !Expect(TokKind::KwDo, "'do'")) return false;
			if(!ParseBlock(s->body, { TokKind::KwEnd }) || !Expect(TokKind::KwEnd, "'end'")) return false;
			out = std::move(s);
			return true;
		}
		if(k == TokKind::KwRepeat){
			Advance();
			auto s = std::make_shared<Stmt>();
			s->kind = Stmt::Kind::Repeat;
			if(!ParseBlock(s->body, { TokKind::KwUntil }) || !Expect(TokKind::KwUntil, "'until'")) return false;
			s->cond = ParseExpr();
			if(!s->cond) return false;
			out = std::move(s);
			return true;
		}
		if(k == TokKind::KwFor){
			Advance();
			if(Peek().kind != TokKind::Ident) return Fail("expected loop variable");
			std::string firstVar = Advance().text;
			if(Match(TokKind::Assign)){
				auto s = std::make_shared<Stmt>();
				s->kind = Stmt::Kind::ForNum;
				s->names.push_back(firstVar);
				s->startExpr = ParseExpr();
				if(!s->startExpr || !Expect(TokKind::Comma, "','")) return false;
				s->endExpr = ParseExpr();
				if(!s->endExpr) return false;
				if(Match(TokKind::Comma)){
					s->stepExpr = ParseExpr();
					if(!s->stepExpr) return false;
				}
				if(!Expect(TokKind::KwDo, "'do'") || !ParseBlock(s->body, { TokKind::KwEnd }) ||
				   !Expect(TokKind::KwEnd, "'end'"))
					return false;
				out = std::move(s);
				return true;
			}
			auto s = std::make_shared<Stmt>();
			s->kind = Stmt::Kind::ForIn;
			s->names.push_back(firstVar);
			while(Match(TokKind::Comma)){
				if(Peek().kind != TokKind::Ident) return Fail("expected loop variable");
				s->names.push_back(Advance().text);
			}
			if(!Expect(TokKind::KwIn, "'in'")) return false;
			ExprPtr iter = ParseExpr();
			if(!iter) return false;
			s->exprs.push_back(iter);
			if(!Expect(TokKind::KwDo, "'do'") || !ParseBlock(s->body, { TokKind::KwEnd }) ||
			   !Expect(TokKind::KwEnd, "'end'"))
				return false;
			out = std::move(s);
			return true;
		}
		if(k == TokKind::KwReturn){
			Advance();
			auto s = std::make_shared<Stmt>();
			s->kind = Stmt::Kind::Return;
			const TokKind nk = Peek().kind;
			if(nk != TokKind::Eof && nk != TokKind::KwEnd && nk != TokKind::KwElse &&
			   nk != TokKind::KwElseIf && nk != TokKind::KwUntil && nk != TokKind::Semi){
				do {
					ExprPtr e = ParseExpr();
					if(!e) return false;
					s->exprs.push_back(e);
				} while(Match(TokKind::Comma));
			}
			out = std::move(s);
			return true;
		}
		if(k == TokKind::KwBreak){
			Advance();
			auto s = std::make_shared<Stmt>();
			s->kind = Stmt::Kind::Break;
			out = std::move(s);
			return true;
		}
		// Assignment or expression statement (function call).
		ExprPtr first = ParsePostfix();
		if(!first) return false;
		if(Peek().kind == TokKind::Assign || Peek().kind == TokKind::Comma){
			auto s = std::make_shared<Stmt>();
			s->kind = Stmt::Kind::Assign;
			s->targets.push_back(first);
			while(Match(TokKind::Comma)){
				ExprPtr t = ParsePostfix();
				if(!t) return false;
				s->targets.push_back(t);
			}
			if(!Expect(TokKind::Assign, "'='")) return false;
			do {
				ExprPtr e = ParseExpr();
				if(!e) return false;
				s->exprs.push_back(e);
			} while(Match(TokKind::Comma));
			out = std::move(s);
			return true;
		}
		auto s = std::make_shared<Stmt>();
		s->kind = Stmt::Kind::ExprStmt;
		s->exprs.push_back(first);
		out = std::move(s);
		return true;
	}

	ExprPtr ParseFuncBody(bool prependSelf = false)
	{
		if(!Expect(TokKind::LParen, "'('")) return nullptr;
		auto fn = std::make_shared<Expr>();
		fn->kind = Expr::Kind::FuncLit;
		if(prependSelf) fn->params.push_back("self");
		if(Peek().kind != TokKind::RParen){
			do {
				if(Peek().kind != TokKind::Ident){ Fail("expected parameter name"); return nullptr; }
				fn->params.push_back(Advance().text);
			} while(Match(TokKind::Comma));
		}
		if(!Expect(TokKind::RParen, "')'")) return nullptr;
		if(!ParseBlock(fn->body, { TokKind::KwEnd }) || !Expect(TokKind::KwEnd, "'end'"))
			return nullptr;
		return fn;
	}

	ExprPtr ParseExpr() { return ParseOr(); }
	ExprPtr ParseOr()
	{
		ExprPtr l = ParseAnd();
		while(l && Match(TokKind::KwOr)){
			auto e = std::make_shared<Expr>(); e->kind = Expr::Kind::Binary; e->op = TokKind::KwOr;
			e->left = l; e->right = ParseAnd(); if(!e->right) return nullptr; l = e;
		}
		return l;
	}
	ExprPtr ParseAnd()
	{
		ExprPtr l = ParseCmp();
		while(l && Match(TokKind::KwAnd)){
			auto e = std::make_shared<Expr>(); e->kind = Expr::Kind::Binary; e->op = TokKind::KwAnd;
			e->left = l; e->right = ParseCmp(); if(!e->right) return nullptr; l = e;
		}
		return l;
	}
	ExprPtr ParseCmp()
	{
		ExprPtr l = ParseConcat();
		while(l){
			const TokKind k = Peek().kind;
			if(k != TokKind::EqEq && k != TokKind::NotEq && k != TokKind::Lt &&
			   k != TokKind::Le && k != TokKind::Gt && k != TokKind::Ge) break;
			Advance();
			auto e = std::make_shared<Expr>(); e->kind = Expr::Kind::Binary; e->op = k;
			e->left = l; e->right = ParseConcat(); if(!e->right) return nullptr; l = e;
		}
		return l;
	}
	ExprPtr ParseConcat()
	{
		ExprPtr l = ParseAdd();
		if(l && Match(TokKind::DotDot)){
			auto e = std::make_shared<Expr>(); e->kind = Expr::Kind::Binary; e->op = TokKind::DotDot;
			e->left = l; e->right = ParseConcat(); if(!e->right) return nullptr; return e;
		}
		return l;
	}
	ExprPtr ParseAdd()
	{
		ExprPtr l = ParseMul();
		while(l && (Peek().kind == TokKind::Plus || Peek().kind == TokKind::Minus)){
			TokKind k = Advance().kind;
			auto e = std::make_shared<Expr>(); e->kind = Expr::Kind::Binary; e->op = k;
			e->left = l; e->right = ParseMul(); if(!e->right) return nullptr; l = e;
		}
		return l;
	}
	ExprPtr ParseMul()
	{
		ExprPtr l = ParseUnary();
		while(l && (Peek().kind == TokKind::Star || Peek().kind == TokKind::Slash ||
		            Peek().kind == TokKind::IntDiv || Peek().kind == TokKind::Percent)){
			TokKind k = Advance().kind;
			auto e = std::make_shared<Expr>(); e->kind = Expr::Kind::Binary; e->op = k;
			e->left = l; e->right = ParseUnary(); if(!e->right) return nullptr; l = e;
		}
		return l;
	}
	ExprPtr ParseUnary()
	{
		const TokKind k = Peek().kind;
		if(k == TokKind::Minus || k == TokKind::KwNot || k == TokKind::Hash){
			Advance();
			auto e = std::make_shared<Expr>(); e->kind = Expr::Kind::Unary; e->op = k;
			e->left = ParseUnary(); if(!e->left) return nullptr; return e;
		}
		return ParsePow();
	}
	ExprPtr ParsePow()
	{
		ExprPtr l = ParsePostfix();
		if(l && Match(TokKind::Caret)){
			auto e = std::make_shared<Expr>(); e->kind = Expr::Kind::Binary; e->op = TokKind::Caret;
			e->left = l; e->right = ParseUnary(); if(!e->right) return nullptr; return e;
		}
		return l;
	}
	ExprPtr ParsePostfix()
	{
		ExprPtr cur = ParsePrimary();
		while(cur){
			if(Match(TokKind::Dot)){
				if(Peek().kind != TokKind::Ident){ Fail("expected field name"); return nullptr; }
				auto e = std::make_shared<Expr>(); e->kind = Expr::Kind::Field;
				e->left = cur; e->str = Advance().text; cur = e;
			}else if(Match(TokKind::LBracket)){
				auto e = std::make_shared<Expr>(); e->kind = Expr::Kind::Index;
				e->left = cur; e->right = ParseExpr();
				if(!e->right || !Expect(TokKind::RBracket, "']'")) return nullptr;
				cur = e;
			}else if(Match(TokKind::Colon)){
				if(Peek().kind != TokKind::Ident){ Fail("expected method name"); return nullptr; }
				auto e = std::make_shared<Expr>(); e->kind = Expr::Kind::MethodCall;
				e->left = cur; e->str = Advance().text;
				if(!ParseCallArgs(e->args)) return nullptr;
				cur = e;
			}else if(Peek().kind == TokKind::LParen || Peek().kind == TokKind::String || Peek().kind == TokKind::LBrace){
				auto e = std::make_shared<Expr>(); e->kind = Expr::Kind::Call;
				e->left = cur;
				if(!ParseCallArgs(e->args)) return nullptr;
				cur = e;
			}else{
				break;
			}
		}
		return cur;
	}
	bool ParseCallArgs(std::vector<ExprPtr> &args)
	{
		if(Peek().kind == TokKind::String){
			auto s = std::make_shared<Expr>(); s->kind = Expr::Kind::String; s->str = Advance().text;
			args.push_back(s); return true;
		}
		if(Peek().kind == TokKind::LBrace){
			ExprPtr t = ParseTableCtor(); if(!t) return false;
			args.push_back(t); return true;
		}
		if(!Expect(TokKind::LParen, "'('")) return false;
		if(Peek().kind != TokKind::RParen){
			do {
				ExprPtr a = ParseExpr();
				if(!a) return false;
				args.push_back(a);
			} while(Match(TokKind::Comma));
		}
		return Expect(TokKind::RParen, "')'");
	}
	ExprPtr ParseTableCtor()
	{
		if(!Expect(TokKind::LBrace, "'{'")) return nullptr;
		auto t = std::make_shared<Expr>();
		t->kind = Expr::Kind::TableCtor;
		while(Peek().kind != TokKind::RBrace && Peek().kind != TokKind::Eof){
			if(Match(TokKind::LBracket)){
				ExprPtr k = ParseExpr();
				if(!k || !Expect(TokKind::RBracket, "']'") || !Expect(TokKind::Assign, "'='")) return nullptr;
				ExprPtr v = ParseExpr(); if(!v) return nullptr;
				t->tableItems.push_back({ k, v });
			}else if(Peek().kind == TokKind::Ident && Peek(1).kind == TokKind::Assign){
				auto k = std::make_shared<Expr>(); k->kind = Expr::Kind::String; k->str = Advance().text;
				Advance(); // '='
				ExprPtr v = ParseExpr(); if(!v) return nullptr;
				t->tableItems.push_back({ k, v });
			}else{
				ExprPtr v = ParseExpr(); if(!v) return nullptr;
				t->tableItems.push_back({ nullptr, v });
			}
			if(!Match(TokKind::Comma) && !Match(TokKind::Semi)) break;
		}
		if(!Expect(TokKind::RBrace, "'}'")) return nullptr;
		return t;
	}
	ExprPtr ParsePrimary()
	{
		const Token &t = Peek();
		if(t.kind == TokKind::KwNil){ Advance(); auto e = std::make_shared<Expr>(); e->kind = Expr::Kind::Nil; return e; }
		if(t.kind == TokKind::KwTrue || t.kind == TokKind::KwFalse){
			bool v = (t.kind == TokKind::KwTrue); Advance();
			auto e = std::make_shared<Expr>(); e->kind = Expr::Kind::Bool; e->b = v; return e;
		}
		if(t.kind == TokKind::Number){
			double v = t.num; Advance();
			auto e = std::make_shared<Expr>(); e->kind = Expr::Kind::Number; e->num = v; return e;
		}
		if(t.kind == TokKind::String){
			std::string s = t.text; Advance();
			auto e = std::make_shared<Expr>(); e->kind = Expr::Kind::String; e->str = std::move(s); return e;
		}
		if(t.kind == TokKind::Ident){
			std::string s = t.text; Advance();
			auto e = std::make_shared<Expr>(); e->kind = Expr::Kind::Var; e->str = std::move(s); return e;
		}
		if(t.kind == TokKind::LParen){
			Advance();
			ExprPtr e = ParseExpr();
			if(!e || !Expect(TokKind::RParen, "')'")) return nullptr;
			return e;
		}
		if(t.kind == TokKind::LBrace) return ParseTableCtor();
		if(t.kind == TokKind::KwFunction){ Advance(); return ParseFuncBody(); }
		Fail("unexpected token");
		return nullptr;
	}

	const std::vector<Token> &m_toks;
	std::string &m_err;
	size_t m_pos = 0;
	int m_depth = 0;
};

struct Env {
	std::shared_ptr<Env> parent;
	std::map<std::string, Value> vars;

	explicit Env(std::shared_ptr<Env> p = nullptr) : parent(std::move(p)) {}

	bool HasLocal(const std::string &k) const { return vars.find(k) != vars.end(); }

	Value Get(const std::string &k) const
	{
		auto it = vars.find(k);
		if(it != vars.end()) return it->second;
		if(parent) return parent->Get(k);
		return Value::Nil();
	}

	bool AssignExisting(const std::string &k, const Value &v)
	{
		auto it = vars.find(k);
		if(it != vars.end()){ it->second = v; return true; }
		if(parent) return parent->AssignExisting(k, v);
		return false;
	}
};

} // namespace detail

struct Closure {
	std::vector<std::string> params;
	std::vector<detail::StmtPtr> body;
	std::shared_ptr<detail::Env> capturedEnv;
};

class Vm {
public:
	using PrintFn = std::function<void(const std::string &)>;

	Vm()
	{
		m_globals = NewTable();
		RegisterStdLib();
	}

	~Vm()
	{
		m_globals.reset();
		CollectCycles();
	}

	Vm(const Vm &) = delete;
	Vm &operator=(const Vm &) = delete;
	Vm(Vm &&) noexcept = default;
	Vm &operator=(Vm &&) noexcept = default;

	void CollectGarbage() { CollectCycles(); }

	void SetInstructionBudget(uint64_t budget) { m_stepBudget = budget; }
	void SetPrintHandler(PrintFn fn) { m_printFn = std::move(fn); }
	const std::string &LastError() const { return m_error; }
	void ClearError() { m_error.clear(); }

	std::shared_ptr<Table> Globals() const { return m_globals; }

	void SetGlobal(const std::string &name, const Value &v) { m_globals->SetField(name, v); }
	Value GetGlobal(const std::string &name) const { return m_globals->GetField(name); }

	std::shared_ptr<Table> EnsureTable(const std::string &globalName)
	{
		Value existing = m_globals->GetField(globalName);
		if(existing.type == Value::Type::Table && existing.tbl)
			return existing.tbl;
		auto t = NewTable();
		m_globals->SetField(globalName, Value::MakeTable(t));
		return t;
	}

	bool Exec(const std::string &source, std::vector<Value> *returnsOut = nullptr)
	{
		m_error.clear();
		m_steps = 0;
		m_callDepth = 0;
		std::vector<detail::Token> toks;
		if(!detail::Lex(source, toks, m_error))
			return false;
		detail::Parser parser(toks, m_error);
		std::vector<detail::StmtPtr> chunk;
		if(!parser.ParseChunk(chunk))
			return false;
		{
			auto rootEnv = NewEnv(nullptr);
			Flow flow{};
			ExecBlock(chunk, rootEnv, flow);
			if(returnsOut && m_error.empty())
				*returnsOut = std::move(flow.returns);
		}
		CollectCycles();
		return m_error.empty();
	}

	bool Call(const Value &callee, const std::vector<Value> &args, std::vector<Value> *returnsOut = nullptr)
	{
		m_error.clear();
		m_steps = 0;
		m_callDepth = 0;
		{
			std::vector<Value> ret = Invoke(callee, args);
			if(returnsOut && m_error.empty())
				*returnsOut = std::move(ret);
		}
		if(m_envs.size() + m_closures.size() + m_tables.size() >= 64)
			CollectCycles();
		return m_error.empty();
	}

	void RaiseError(const std::string &msg)
	{
		if(m_error.empty()) m_error = msg;
	}

private:
	struct Flow {
		bool doReturn = false;
		bool doBreak = false;
		std::vector<Value> returns;
	};

	bool Step()
	{
		if(!m_error.empty()) return false;
		if(++m_steps > m_stepBudget){
			m_error = "instruction budget exceeded (" + std::to_string(m_stepBudget) + " steps)";
			return false;
		}
		return true;
	}

	void RegisterStdLib()
	{
		m_globals->SetField("print", Value::MakeNative([](Vm &vm, const std::vector<Value> &args) -> std::vector<Value> {
			std::string line;
			for(size_t i = 0; i < args.size(); ++i){
				if(i > 0) line += "\t";
				line += args[i].ToString();
			}
			if(vm.m_printFn) vm.m_printFn(line);
			return {};
		}));
		m_globals->SetField("tostring", Value::MakeNative([](Vm &, const std::vector<Value> &args) -> std::vector<Value> {
			return { Value::String(args.empty() ? "nil" : args[0].ToString()) };
		}));
		m_globals->SetField("tonumber", Value::MakeNative([](Vm &, const std::vector<Value> &args) -> std::vector<Value> {
			if(args.empty()) return { Value::Nil() };
			if(args[0].type == Value::Type::Number) return { args[0] };
			if(args[0].type == Value::Type::String){
				char *end = nullptr;
				const double v = std::strtod(args[0].str.c_str(), &end);
				if(end != args[0].str.c_str()) return { Value::Number(v) };
			}
			return { Value::Nil() };
		}));
		m_globals->SetField("type", Value::MakeNative([](Vm &, const std::vector<Value> &args) -> std::vector<Value> {
			return { Value::String(args.empty() ? "nil" : args[0].TypeName()) };
		}));
		m_globals->SetField("error", Value::MakeNative([](Vm &vm, const std::vector<Value> &args) -> std::vector<Value> {
			vm.RaiseError(args.empty() ? "error" : args[0].ToString());
			return {};
		}));
		m_globals->SetField("assert", Value::MakeNative([](Vm &vm, const std::vector<Value> &args) -> std::vector<Value> {
			if(args.empty() || !args[0].IsTruthy()){
				vm.RaiseError(args.size() >= 2 ? args[1].ToString() : "assertion failed");
				return {};
			}
			return args;
		}));
		m_globals->SetField("pcall", Value::MakeNative([](Vm &vm, const std::vector<Value> &args) -> std::vector<Value> {
			if(args.empty()) return { Value::Bool(false), Value::String("pcall expects a function") };
			std::vector<Value> callArgs(args.begin() + 1, args.end());
			const std::string savedErr = vm.m_error;
			vm.m_error.clear();
			std::vector<Value> ret = vm.Invoke(args[0], callArgs);
			if(!vm.m_error.empty()){
				const std::string err = vm.m_error;
				vm.m_error = savedErr;
				return { Value::Bool(false), Value::String(err) };
			}
			vm.m_error = savedErr;
			std::vector<Value> out;
			out.push_back(Value::Bool(true));
			for(auto &v : ret) out.push_back(std::move(v));
			return out;
		}));

		// math library
		auto mathTbl = EnsureTable("math");
		mathTbl->SetField("pi", Value::Number(3.14159265358979323846));
		mathTbl->SetField("huge", Value::Number(1e308));
		auto regMath1 = [&](const char *name, double(*fn)(double)) {
			mathTbl->SetField(name, Value::MakeNative([fn](Vm &, const std::vector<Value> &a) -> std::vector<Value> {
				return { Value::Number(a.empty() ? 0.0 : fn(a[0].AsNumber())) };
			}));
		};
		regMath1("abs", std::fabs);
		regMath1("floor", std::floor);
		regMath1("ceil", std::ceil);
		regMath1("sin", std::sin);
		regMath1("cos", std::cos);
		regMath1("tan", std::tan);
		regMath1("sqrt", std::sqrt);
		mathTbl->SetField("atan2", Value::MakeNative([](Vm &, const std::vector<Value> &a) -> std::vector<Value> {
			return { Value::Number(a.size() >= 2 ? std::atan2(a[0].AsNumber(), a[1].AsNumber()) : 0.0) };
		}));
		mathTbl->SetField("min", Value::MakeNative([](Vm &, const std::vector<Value> &a) -> std::vector<Value> {
			if(a.empty()) return { Value::Number(0.0) };
			double m = a[0].AsNumber();
			for(size_t i = 1; i < a.size(); ++i) m = std::min(m, a[i].AsNumber());
			return { Value::Number(m) };
		}));
		mathTbl->SetField("max", Value::MakeNative([](Vm &, const std::vector<Value> &a) -> std::vector<Value> {
			if(a.empty()) return { Value::Number(0.0) };
			double m = a[0].AsNumber();
			for(size_t i = 1; i < a.size(); ++i) m = std::max(m, a[i].AsNumber());
			return { Value::Number(m) };
		}));
		mathTbl->SetField("clamp", Value::MakeNative([](Vm &, const std::vector<Value> &a) -> std::vector<Value> {
			if(a.size() < 3) return { Value::Number(a.empty() ? 0.0 : a[0].AsNumber()) };
			return { Value::Number(std::clamp(a[0].AsNumber(), a[1].AsNumber(), a[2].AsNumber())) };
		}));

		// string library
		auto strTbl = EnsureTable("string");
		strTbl->SetField("len", Value::MakeNative([](Vm &, const std::vector<Value> &a) -> std::vector<Value> {
			return { Value::Number(a.empty() ? 0.0 : double(a[0].ToString().size())) };
		}));
		strTbl->SetField("upper", Value::MakeNative([](Vm &, const std::vector<Value> &a) -> std::vector<Value> {
			std::string s = a.empty() ? std::string() : a[0].ToString();
			for(char &c : s) if(c >= 'a' && c <= 'z') c = char(c - 'a' + 'A');
			return { Value::String(std::move(s)) };
		}));
		strTbl->SetField("lower", Value::MakeNative([](Vm &, const std::vector<Value> &a) -> std::vector<Value> {
			std::string s = a.empty() ? std::string() : a[0].ToString();
			for(char &c : s) if(c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
			return { Value::String(std::move(s)) };
		}));
		strTbl->SetField("sub", Value::MakeNative([](Vm &, const std::vector<Value> &a) -> std::vector<Value> {
			if(a.size() < 2) return { Value::String("") };
			const std::string s = a[0].ToString();
			const int len = int(s.size());
			int i = int(a[1].AsNumber(1));
			int j = a.size() >= 3 ? int(a[2].AsNumber(len)) : len;
			if(i < 0) i = len + i + 1;
			if(j < 0) j = len + j + 1;
			i = std::max(1, i);
			j = std::min(len, j);
			if(i > j || len == 0) return { Value::String("") };
			return { Value::String(s.substr(size_t(i - 1), size_t(j - i + 1))) };
		}));

		// table library
		auto tblLib = EnsureTable("table");
		tblLib->SetField("insert", Value::MakeNative([](Vm &, const std::vector<Value> &a) -> std::vector<Value> {
			if(a.size() < 2 || a[0].type != Value::Type::Table || !a[0].tbl) return {};
			const int64_t next = a[0].tbl->SequenceLength() + 1;
			a[0].tbl->Set(Value::Number(double(next)), a[1]);
			return {};
		}));
		tblLib->SetField("concat", Value::MakeNative([](Vm &, const std::vector<Value> &a) -> std::vector<Value> {
			if(a.empty() || a[0].type != Value::Type::Table || !a[0].tbl) return { Value::String("") };
			const std::string sep = a.size() >= 2 ? a[1].ToString() : "";
			const int64_t len = a[0].tbl->SequenceLength();
			std::string out;
			for(int64_t i = 1; i <= len; ++i){
				if(i > 1) out += sep;
				out += a[0].tbl->Get(Value::Number(double(i))).ToString();
			}
			return { Value::String(std::move(out)) };
		}));
	}

	std::vector<Value> Invoke(const Value &callee, const std::vector<Value> &args)
	{
		if(!Step()) return {};
		if(++m_callDepth > 64){
			RaiseError("call stack overflow");
			--m_callDepth;
			return {};
		}
		std::vector<Value> res;
		if(callee.type == Value::Type::Native && callee.native){
			res = callee.native(*this, args);
		}else if(callee.type == Value::Type::Closure && callee.closure){
			auto env = NewEnv(callee.closure->capturedEnv);
			for(size_t i = 0; i < callee.closure->params.size(); ++i){
				env->vars[callee.closure->params[i]] = (i < args.size()) ? args[i] : Value::Nil();
			}
			Flow flow{};
			ExecBlock(callee.closure->body, env, flow);
			res = std::move(flow.returns);
		}else{
			RaiseError(std::string("attempt to call a ") + callee.TypeName() + " value");
		}
		--m_callDepth;
		return res;
	}

	Value EvalOne(const detail::ExprPtr &e, const std::shared_ptr<detail::Env> &env)
	{
		auto v = EvalMulti(e, env);
		return v.empty() ? Value::Nil() : v[0];
	}

	std::vector<Value> EvalMulti(const detail::ExprPtr &e, const std::shared_ptr<detail::Env> &env)
	{
		if(!e || !Step()) return { Value::Nil() };
		using K = detail::Expr::Kind;
		switch(e->kind){
		case K::Nil: return { Value::Nil() };
		case K::Bool: return { Value::Bool(e->b) };
		case K::Number: return { Value::Number(e->num) };
		case K::String: return { Value::String(e->str) };
		case K::Var: {
			if(env){
				// Search lexical scopes first, then globals.
				for(auto cur = env; cur; cur = cur->parent){
					auto it = cur->vars.find(e->str);
					if(it != cur->vars.end()) return { it->second };
				}
			}
			return { m_globals->GetField(e->str) };
		}
		case K::Unary: {
			Value v = EvalOne(e->left, env);
			if(e->op == detail::TokKind::Minus) return { Value::Number(-v.AsNumber()) };
			if(e->op == detail::TokKind::KwNot) return { Value::Bool(!v.IsTruthy()) };
			if(e->op == detail::TokKind::Hash){
				if(v.type == Value::Type::String) return { Value::Number(double(v.str.size())) };
				if(v.type == Value::Type::Table && v.tbl) return { Value::Number(double(v.tbl->SequenceLength())) };
				return { Value::Number(0.0) };
			}
			return { Value::Nil() };
		}
		case K::Binary: {
			if(e->op == detail::TokKind::KwAnd){
				Value l = EvalOne(e->left, env);
				return { l.IsTruthy() ? EvalOne(e->right, env) : l };
			}
			if(e->op == detail::TokKind::KwOr){
				Value l = EvalOne(e->left, env);
				return { l.IsTruthy() ? l : EvalOne(e->right, env) };
			}
			Value l = EvalOne(e->left, env);
			Value r = EvalOne(e->right, env);
			switch(e->op){
			case detail::TokKind::Plus: return { Value::Number(l.AsNumber() + r.AsNumber()) };
			case detail::TokKind::Minus: return { Value::Number(l.AsNumber() - r.AsNumber()) };
			case detail::TokKind::Star: return { Value::Number(l.AsNumber() * r.AsNumber()) };
			case detail::TokKind::Slash: return { Value::Number(r.AsNumber() != 0.0 ? l.AsNumber() / r.AsNumber() : 0.0) };
			case detail::TokKind::IntDiv: return { Value::Number(r.AsNumber() != 0.0 ? std::floor(l.AsNumber() / r.AsNumber()) : 0.0) };
			case detail::TokKind::Percent: {
				const double b = r.AsNumber();
				return { Value::Number(b != 0.0 ? std::fmod(l.AsNumber(), b) : 0.0) };
			}
			case detail::TokKind::Caret: return { Value::Number(std::pow(l.AsNumber(), r.AsNumber())) };
			case detail::TokKind::DotDot: return { Value::String(l.ToString() + r.ToString()) };
			case detail::TokKind::EqEq: return { Value::Bool(l.Equals(r)) };
			case detail::TokKind::NotEq: return { Value::Bool(!l.Equals(r)) };
			case detail::TokKind::Lt: return { Value::Bool(l.type == Value::Type::String && r.type == Value::Type::String ? l.str < r.str : l.AsNumber() < r.AsNumber()) };
			case detail::TokKind::Le: return { Value::Bool(l.type == Value::Type::String && r.type == Value::Type::String ? l.str <= r.str : l.AsNumber() <= r.AsNumber()) };
			case detail::TokKind::Gt: return { Value::Bool(l.type == Value::Type::String && r.type == Value::Type::String ? l.str > r.str : l.AsNumber() > r.AsNumber()) };
			case detail::TokKind::Ge: return { Value::Bool(l.type == Value::Type::String && r.type == Value::Type::String ? l.str >= r.str : l.AsNumber() >= r.AsNumber()) };
			default: return { Value::Nil() };
			}
		}
		case K::Field: {
			Value obj = EvalOne(e->left, env);
			if(obj.type == Value::Type::Table && obj.tbl) return { obj.tbl->GetField(e->str) };
			return { Value::Nil() };
		}
		case K::Index: {
			Value obj = EvalOne(e->left, env);
			Value key = EvalOne(e->right, env);
			if(obj.type == Value::Type::Table && obj.tbl) return { obj.tbl->Get(key) };
			return { Value::Nil() };
		}
		case K::TableCtor: {
			auto tbl = NewTable();
			int64_t arrIdx = 1;
			for(const auto &item : e->tableItems){
				if(!item.first){
					tbl->Set(Value::Number(double(arrIdx++)), EvalOne(item.second, env));
				}else{
					Value k = EvalOne(item.first, env);
					Value v = EvalOne(item.second, env);
					tbl->Set(k, v);
				}
			}
			return { Value::MakeTable(tbl) };
		}
		case K::FuncLit: {
			auto c = NewClosure();
			c->params = e->params;
			c->body = e->body;
			c->capturedEnv = env;
			return { Value::MakeClosure(c) };
		}
		case K::Call: {
			Value fn = EvalOne(e->left, env);
			std::vector<Value> args;
			for(size_t i = 0; i < e->args.size(); ++i){
				if(i + 1 == e->args.size()){
					auto tail = EvalMulti(e->args[i], env);
					for(auto &v : tail) args.push_back(std::move(v));
				}else{
					args.push_back(EvalOne(e->args[i], env));
				}
			}
			return Invoke(fn, args);
		}
		case K::MethodCall: {
			Value obj = EvalOne(e->left, env);
			if(obj.type != Value::Type::Table || !obj.tbl){
				RaiseError("attempt to call method on non-table");
				return {};
			}
			Value fn = obj.tbl->GetField(e->str);
			std::vector<Value> args;
			args.push_back(obj);
			for(const auto &a : e->args) args.push_back(EvalOne(a, env));
			return Invoke(fn, args);
		}
		}
		return { Value::Nil() };
	}

	void AssignTarget(const detail::ExprPtr &target, const Value &val, const std::shared_ptr<detail::Env> &env)
	{
		if(!target) return;
		if(target->kind == detail::Expr::Kind::Var){
			if(env && env->AssignExisting(target->str, val))
				return;
			m_globals->SetField(target->str, val);
		}else if(target->kind == detail::Expr::Kind::Field){
			Value obj = EvalOne(target->left, env);
			if(obj.type == Value::Type::Table && obj.tbl)
				obj.tbl->SetField(target->str, val);
		}else if(target->kind == detail::Expr::Kind::Index){
			Value obj = EvalOne(target->left, env);
			Value key = EvalOne(target->right, env);
			if(obj.type == Value::Type::Table && obj.tbl)
				obj.tbl->Set(key, val);
		}
	}

	void ExecBlock(const std::vector<detail::StmtPtr> &stmts, const std::shared_ptr<detail::Env> &env, Flow &flow)
	{
		auto blockEnv = NewEnv(env);
		for(const auto &s : stmts){
			if(!Step() || flow.doReturn || flow.doBreak) break;
			ExecStmt(s, blockEnv, flow);
		}
	}

	void ExecStmt(const detail::StmtPtr &s, const std::shared_ptr<detail::Env> &env, Flow &flow)
	{
		if(!s || !Step()) return;
		using K = detail::Stmt::Kind;
		switch(s->kind){
		case K::LocalDecl: {
			std::vector<Value> vals;
			for(size_t i = 0; i < s->exprs.size(); ++i){
				if(i + 1 == s->exprs.size()){
					auto tail = EvalMulti(s->exprs[i], env);
					for(auto &v : tail) vals.push_back(std::move(v));
				}else{
					vals.push_back(EvalOne(s->exprs[i], env));
				}
			}
			for(size_t i = 0; i < s->names.size(); ++i)
				env->vars[s->names[i]] = (i < vals.size()) ? vals[i] : Value::Nil();
			break;
		}
		case K::Assign: {
			std::vector<Value> vals;
			for(size_t i = 0; i < s->exprs.size(); ++i){
				if(i + 1 == s->exprs.size()){
					auto tail = EvalMulti(s->exprs[i], env);
					for(auto &v : tail) vals.push_back(std::move(v));
				}else{
					vals.push_back(EvalOne(s->exprs[i], env));
				}
			}
			for(size_t i = 0; i < s->targets.size(); ++i)
				AssignTarget(s->targets[i], (i < vals.size()) ? vals[i] : Value::Nil(), env);
			break;
		}
		case K::ExprStmt:
			if(!s->exprs.empty()) EvalMulti(s->exprs[0], env);
			break;
		case K::If: {
			bool matched = false;
			for(const auto &br : s->branches){
				if(EvalOne(br.first, env).IsTruthy()){
					ExecBlock(br.second, env, flow);
					matched = true;
					break;
				}
			}
			if(!matched && !s->elseBody.empty())
				ExecBlock(s->elseBody, env, flow);
			break;
		}
		case K::While: {
			while(Step() && EvalOne(s->cond, env).IsTruthy()){
				ExecBlock(s->body, env, flow);
				if(flow.doReturn) break;
				if(flow.doBreak){ flow.doBreak = false; break; }
			}
			break;
		}
		case K::Repeat: {
			do {
				ExecBlock(s->body, env, flow);
				if(flow.doReturn) break;
				if(flow.doBreak){ flow.doBreak = false; break; }
			} while(Step() && !EvalOne(s->cond, env).IsTruthy());
			break;
		}
		case K::ForNum: {
			const double startV = EvalOne(s->startExpr, env).AsNumber();
			const double endV = EvalOne(s->endExpr, env).AsNumber();
			const double stepV = s->stepExpr ? EvalOne(s->stepExpr, env).AsNumber(1.0) : 1.0;
			if(stepV == 0.0){ RaiseError("for loop step cannot be zero"); break; }
			for(double cur = startV; (stepV > 0 ? cur <= endV : cur >= endV) && Step(); cur += stepV){
				auto loopEnv = NewEnv(env);
				loopEnv->vars[s->names[0]] = Value::Number(cur);
				ExecBlock(s->body, loopEnv, flow);
				if(flow.doReturn) break;
				if(flow.doBreak){ flow.doBreak = false; break; }
			}
			break;
		}
		case K::ForIn: {
			// Supports `for k, v in pairs(t)` and `for i, v in ipairs(t)`.
			if(s->exprs.empty()) break;
			const auto &call = s->exprs[0];
			if(call->kind == detail::Expr::Kind::Call && call->left &&
			   call->left->kind == detail::Expr::Kind::Var && !call->args.empty()){
				const std::string &iterName = call->left->str;
				Value tblVal = EvalOne(call->args[0], env);
				if(tblVal.type != Value::Type::Table || !tblVal.tbl) break;
				if(iterName == "ipairs"){
					const int64_t len = tblVal.tbl->SequenceLength();
					for(int64_t idx = 1; idx <= len && Step(); ++idx){
						auto loopEnv = NewEnv(env);
						if(s->names.size() >= 1) loopEnv->vars[s->names[0]] = Value::Number(double(idx));
						if(s->names.size() >= 2) loopEnv->vars[s->names[1]] = tblVal.tbl->Get(Value::Number(double(idx)));
						ExecBlock(s->body, loopEnv, flow);
						if(flow.doReturn) break;
						if(flow.doBreak){ flow.doBreak = false; break; }
					}
				}else if(iterName == "pairs"){
					for(const auto &kv : tblVal.tbl->intEntries){
						if(!Step()) break;
						auto loopEnv = NewEnv(env);
						if(s->names.size() >= 1) loopEnv->vars[s->names[0]] = Value::Number(double(kv.first));
						if(s->names.size() >= 2) loopEnv->vars[s->names[1]] = kv.second;
						ExecBlock(s->body, loopEnv, flow);
						if(flow.doReturn) break;
						if(flow.doBreak){ flow.doBreak = false; break; }
					}
					if(!flow.doReturn){
						for(const auto &kv : tblVal.tbl->strEntries){
							if(!Step()) break;
							auto loopEnv = NewEnv(env);
							if(s->names.size() >= 1) loopEnv->vars[s->names[0]] = Value::String(kv.first);
							if(s->names.size() >= 2) loopEnv->vars[s->names[1]] = kv.second;
							ExecBlock(s->body, loopEnv, flow);
							if(flow.doReturn) break;
							if(flow.doBreak){ flow.doBreak = false; break; }
						}
					}
				}
			}
			break;
		}
		case K::Return: {
			flow.returns.clear();
			for(size_t i = 0; i < s->exprs.size(); ++i){
				if(i + 1 == s->exprs.size()){
					auto tail = EvalMulti(s->exprs[i], env);
					for(auto &v : tail) flow.returns.push_back(std::move(v));
				}else{
					flow.returns.push_back(EvalOne(s->exprs[i], env));
				}
			}
			flow.doReturn = true;
			break;
		}
		case K::Break:
			flow.doBreak = true;
			break;
		}
	}

	std::shared_ptr<detail::Env> NewEnv(std::shared_ptr<detail::Env> parent)
	{
		auto e = std::make_shared<detail::Env>(std::move(parent));
		m_envs.push_back(e);
		return e;
	}

	std::shared_ptr<Closure> NewClosure()
	{
		auto c = std::make_shared<Closure>();
		m_closures.push_back(c);
		return c;
	}

	std::shared_ptr<Table> NewTable()
	{
		auto t = std::make_shared<Table>();
		m_tables.push_back(t);
		return t;
	}

	void CollectCycles()
	{
		std::vector<std::shared_ptr<detail::Env>> liveEnvs;
		std::vector<std::shared_ptr<Closure>> liveClosures;
		std::vector<std::shared_ptr<Table>> liveTables;

		auto pruneAndLock = [](auto &weakVec, auto &liveVec) {
			size_t writeIdx = 0;
			liveVec.reserve(weakVec.size());
			for(size_t i = 0; i < weakVec.size(); ++i){
				if(auto sp = weakVec[i].lock()){
					liveVec.push_back(std::move(sp));
					if(writeIdx != i) weakVec[writeIdx] = std::move(weakVec[i]);
					++writeIdx;
				}
			}
			weakVec.resize(writeIdx);
		};

		pruneAndLock(m_envs, liveEnvs);
		pruneAndLock(m_closures, liveClosures);
		pruneAndLock(m_tables, liveTables);

		const size_t nEnv = liveEnvs.size();
		const size_t nCls = liveClosures.size();
		const size_t nTbl = liveTables.size();
		const size_t total = nEnv + nCls + nTbl;
		if(total == 0)
			return;

		std::unordered_map<const void *, size_t> ptrToIdx;
		ptrToIdx.reserve(total * 2);

		std::vector<long> trialRef(total, 0);
		for(size_t i = 0; i < nEnv; ++i){
			ptrToIdx[liveEnvs[i].get()] = i;
			trialRef[i] = liveEnvs[i].use_count() - 1;
		}
		for(size_t i = 0; i < nCls; ++i){
			const size_t idx = nEnv + i;
			ptrToIdx[liveClosures[i].get()] = idx;
			trialRef[idx] = liveClosures[i].use_count() - 1;
		}
		for(size_t i = 0; i < nTbl; ++i){
			const size_t idx = nEnv + nCls + i;
			ptrToIdx[liveTables[i].get()] = idx;
			trialRef[idx] = liveTables[i].use_count() - 1;
		}

		std::vector<std::vector<size_t>> edges(total);
		auto addEdge = [&](size_t from, const void *targetPtr) {
			if(!targetPtr) return;
			auto it = ptrToIdx.find(targetPtr);
			if(it != ptrToIdx.end()){
				edges[from].push_back(it->second);
				--trialRef[it->second];
			}
		};
		auto addValueEdges = [&](size_t from, const Value &v) {
			if(v.tbl) addEdge(from, v.tbl.get());
			if(v.closure) addEdge(from, v.closure.get());
		};

		for(size_t i = 0; i < nEnv; ++i){
			if(liveEnvs[i]->parent)
				addEdge(i, liveEnvs[i]->parent.get());
			for(const auto &kv : liveEnvs[i]->vars)
				addValueEdges(i, kv.second);
		}
		for(size_t i = 0; i < nCls; ++i){
			if(liveClosures[i]->capturedEnv)
				addEdge(nEnv + i, liveClosures[i]->capturedEnv.get());
		}
		for(size_t i = 0; i < nTbl; ++i){
			const size_t from = nEnv + nCls + i;
			for(const auto &kv : liveTables[i]->intEntries)
				addValueEdges(from, kv.second);
			for(const auto &kv : liveTables[i]->strEntries)
				addValueEdges(from, kv.second);
		}

		std::vector<uint8_t> reachable(total, 0);
		std::vector<size_t> stack;
		stack.reserve(total);
		for(size_t i = 0; i < total; ++i){
			if(trialRef[i] > 0){
				reachable[i] = 1;
				stack.push_back(i);
			}
		}
		while(!stack.empty()){
			const size_t u = stack.back();
			stack.pop_back();
			for(size_t v : edges[u]){
				if(!reachable[v]){
					reachable[v] = 1;
					stack.push_back(v);
				}
			}
		}

		bool brokeAny = false;
		for(size_t i = 0; i < nEnv; ++i){
			if(!reachable[i]){
				liveEnvs[i]->vars.clear();
				liveEnvs[i]->parent.reset();
				brokeAny = true;
			}
		}
		for(size_t i = 0; i < nCls; ++i){
			if(!reachable[nEnv + i]){
				liveClosures[i]->capturedEnv.reset();
				liveClosures[i]->body.clear();
				brokeAny = true;
			}
		}
		for(size_t i = 0; i < nTbl; ++i){
			if(!reachable[nEnv + nCls + i]){
				liveTables[i]->intEntries.clear();
				liveTables[i]->strEntries.clear();
				brokeAny = true;
			}
		}

		liveEnvs.clear();
		liveClosures.clear();
		liveTables.clear();

		if(brokeAny){
			auto compact = [](auto &weakVec) {
				weakVec.erase(
					std::remove_if(weakVec.begin(), weakVec.end(),
						[](const auto &wp) { return wp.expired(); }),
					weakVec.end());
			};
			compact(m_envs);
			compact(m_closures);
			compact(m_tables);
		}
	}

	std::shared_ptr<Table> m_globals;
	std::vector<std::weak_ptr<detail::Env>> m_envs;
	std::vector<std::weak_ptr<Closure>> m_closures;
	std::vector<std::weak_ptr<Table>> m_tables;
	PrintFn m_printFn;
	std::string m_error;
	uint64_t m_stepBudget = 50000;
	uint64_t m_steps = 0;
	int m_callDepth = 0;
};

} // namespace VrLuaVm

#endif // LIBERTYVR_VR_LUA_VM_H
