package {
	import godot.*;

	public class WorkerMesh extends Node {
		private static function buildTriangle():PackedVector3Array {
			var vertices:PackedVector3Array = new PackedVector3Array();
			vertices.append(new Vector3(0, 0, 0));
			vertices.append(new Vector3(1, 0, 0));
			vertices.append(new Vector3(0, 1, 0));
			return vertices;
		}

		public async function saveTriangle(path:String):void {
			var vertices:PackedVector3Array = await Task.run(buildTriangle);
			var arrays:GodotArray = new GodotArray();
			arrays.resize(Mesh.ARRAY_MAX);
			arrays[Mesh.ARRAY_VERTEX] = vertices;
			var mesh:ArrayMesh = new ArrayMesh();
			mesh.addSurfaceFromArrays(Mesh.PRIMITIVE_TRIANGLES, arrays);
			var saved:int = ResourceSaver.save(mesh, path);
			var ok:Boolean = saved == GodotError.OK && mesh.surfaceGetArrayLen(0) == 3;
			trace("WORKER_MESH saved", ok);
			getTree().quit(ok ? 0 : 1);
		}

		override public function _ready():void {
			saveTriangle(OS.getCmdlineUserArgs()[0]);
		}
	}
}
