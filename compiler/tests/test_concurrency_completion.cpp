#include "query_completion.h"

using namespace completion_test;

static const std::string HEAD = "package { import kumikae.concurrent.*; public class Player { ";
static const std::string BODY = HEAD + "public async function tick():void { ";

static void keywords() {
	CHECK(complete(HEAD + "asy| } }").has("async"));
	CHECK(complete("package { asy| }").has("async"));
	CHECK(complete("package { public interface Service { asy| } }").has("async"));
	CHECK(complete(BODY + "var value:int = aw|; } } }").has("await"));
	CHECK(complete(BODY + "for each aw| (var n:int in values) {} } } }").has("await"));
	const auto loops = complete(BODY + "fo| } } }");
	const auto *loop = loops.find("for each await");
	CHECK(loop && loop->edit && loop->edit->text.find("for each await (var ") == 0);
	CHECK(!complete(HEAD + "function plain():void { aw|; } } }").has("await"));
	CHECK(!complete(BODY + "function plain():void { aw|; } } } }").has("await"));
	CHECK(!complete(HEAD + "function plain():void { fo| } } }").has("for each await"));
	CHECK(complete(HEAD + "async function rows():Stream.<int> { yi|; } } }").has("yield"));
	CHECK(!complete(HEAD + "async function rows():Stream.<int> { trace(yi|); } } }").has("yield"));
}

static void types() {
	const auto task = complete(BODY + "var t:Tas|; } } }");
	CHECK(task.has("Task"));
	const auto streams = complete(BODY + "var xs:Str|; } } }");
	const auto *stream = streams.find("Stream");
	CHECK(stream && stream->edit && stream->edit->text == "Stream.<*>");
	const auto worker = complete(BODY + "var actor:Wor|; } } }");
	const auto *type = worker.find("Worker");
	CHECK(type && type->edit && type->edit->text == "Worker.<int,int>" && type->tab_stops.size() == 3);
	const std::string automatic = "package { public class Player { var actor:Wor|; } }";
	const auto imports = complete(automatic);
	const auto *imported = imports.find("Worker");
	CHECK(imported && imported->additional_edit && imported->edit && imported->edit->text == "Worker.<int,int>");
	CHECK(complete("package { import kumikae.concurrent.|; public class Player {} }").has("Parallel"));
	CHECK_EQ(apply_completion(HEAD + "var actor:Wor|.<int,int>; } }", "Worker"), HEAD + "var actor:Worker.<int,int>; } }");
	const auto construct = complete(BODY + "var actor:* = new Wor|; } } }");
	const auto *new_worker = construct.find("Worker");
	CHECK(new_worker && new_worker->edit && new_worker->edit->text == "Worker.<int,int>");
}

static void members() {
	const auto task = complete(BODY + "Task.|; } } }");
	for (const auto name : { "delay", "all", "any", "results", "run", "workers", "supportsWorkerType" }) {
		const auto *item = task.find(name);
		CHECK(item && !item->documentation.empty());
	}
	CHECK(!task.has("cancel"));
	const auto job = complete(BODY + "var t:Task.<int>; t.|; } } }");
	CHECK(job.has("cancel") && !job.has("workers"));
	CHECK(complete(BODY + "Task.delay(0).ca|; } } }").has("cancel"));
	const auto worker = complete(BODY + "var w:Worker.<int,String>; w.|; } } }");
	const auto *post = worker.find("post");
	CHECK(worker.has("close") && worker.has("drain") && post);
	CHECK(post && post->detail.find("post(message:int):uint") != std::string::npos);
	CHECK(complete(BODY + "var n:AtomicInt; n.|; } } }").has("compareExchange"));
	const auto parallel = complete(BODY + "Parallel.|; } } }");
	CHECK(parallel.has("each") && parallel.has("eachAsync"));
	CHECK(complete(BODY + "var words:Task.<String>; (await words).su|; } } }").has("substring"));
}

static void generic_signature_position() {
	const auto text = HEAD + "function pick(actor:Worker.<int,String>, label:String, flag:Boolean):void {} "
			"function demo():void { pick(new Worker.<int,String>(Handler, reply, failure), ";
	Compilation program;
	Unit *unit = program.add("Player.as", text + "'ok', true); } } }");
	program.check(true);
	Queries queries(program);
	const auto help = queries.signature_help(*unit, static_cast<uint32_t>(text.size()));
	CHECK(help && help->active_parameter == 1 && help->active_name == "label");
}

static void async_declarations() {
	const char *base = "package { public class Base { public async function load():int { return 7; } } }";
	for (auto source : { "package { public class Player extends Base { override lo| } }",
			"package { public class Player extends Base { override function lo| } }",
			"package { public class Player extends Base { public override /* mark */ function lo| } }" }) {
		const auto code = apply_completion(source, "load", base);
		Compilation fresh;
		fresh.add("Base.as", base);
		fresh.add("Player.as", code);
		fresh.check();
		CHECK_EQ(fresh.format_diagnostics(), std::string());
		CHECK(code.find("async function load():int") != std::string::npos);
	}
}

static void declarations() {
	const std::string base = "package { public interface Contract { function onMessage(input:int):String; } }";
	for (const auto *source : { "package { public class Player implements Contract { public function onM| } }",
			"package { public class Player implements Contract { onM| } }" }) {
		const auto offered = complete(source, base.c_str());
		const auto *handler = offered.find("onMessage");
		CHECK(handler && handler->edit);
		if (!handler || !handler->edit) continue;
		const auto completed = apply_completion(source, "onMessage", base.c_str());
		CHECK(completed.find("public function onMessage(input:int):String") != std::string::npos);
		Compilation program;
		program.add("Contract.as", base);
		program.add("Player.as", completed);
		program.check();
		CHECK_EQ(program.format_diagnostics(), std::string());
	}
	CHECK(!complete("package { public class Player implements Contract { public function onMessage(input:int):String { return ''; } onM| } }", base.c_str()).has("onMessage"));
}

int main() {
	keywords();
	types();
	members();
	declarations();
	async_declarations();
	generic_signature_position();
	return check::finish();
}
