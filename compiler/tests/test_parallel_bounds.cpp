#include "check.h"
#include "lower.h"

using namespace kas3;

int main() {
	for (auto body : { "v[i+1] = i;", "i = i+1; v[i] = 2;", "v.push(i);", "total += i;", "var alias:Vector.<int> = v; alias[i] = 3;" }) {
		Compilation compilation;
		std::string source = "package { import kumikae.concurrent.Parallel; public class Loop { public function Loop() { "
				"var v:Vector.<int> = new Vector.<int>(8); var total:int = 0; Parallel.each(8, function(i:int):void { ";
		source += body;
		compilation.add("Loop.as", source + " }); } } }");
		compilation.check();
		CHECK(compilation.format_diagnostics(false).find("a parallel body can only update") != std::string::npos);
	}
	Compilation async;
	async.add("Loop.as", R"(package { import kumikae.concurrent.*; public class Loop { public function Loop() {
		var a:AtomicInt = new AtomicInt(); Parallel.eachAsync(8, function(i:int):void { a.add(i); });
	} } })");
	async.check();
	CHECK(async.format_diagnostics(false).find("requires numeric snapshots") != std::string::npos);
	return check::finish();
}
