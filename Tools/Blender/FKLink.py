"""Run with blender --python FKLink.py. Only the current Blender session is changed."""
import hashlib
import json
import os
from pathlib import Path
import struct
import tempfile

import bpy

OUTPUT = Path(__file__).resolve().with_name("scene.fkmesh")
VERTEX = struct.Struct("<9f")


def material_info(material, directory):
    color = (0.8, 0.8, 0.8, 1.0)
    image = None
    if material:
        color = tuple(material.diffuse_color)
        if material.node_tree:
            shader = next((n for n in material.node_tree.nodes if n.type == "BSDF_PRINCIPLED"), None)
            if shader:
                base = shader.inputs["Base Color"]
                color = tuple(base.default_value)
                if base.is_linked and base.links[0].from_node.type == "TEX_IMAGE":
                    image = base.links[0].from_node.image
    if image:
        path = Path(bpy.path.abspath(image.filepath, library=image.library))
        data = image.packed_file.data if image.packed_file else path.read_bytes()
        if data.startswith(b"\x89PNG\r\n\x1a\n"):
            extension = ".png"
        elif data.startswith(b"\xff\xd8"):
            extension = ".jpg"
        else:
            raise ValueError(f"{image.name}: PNG または JPEG を使用してください")
        color = (1.0, 1.0, 1.0, 1.0)
    else:
        # A shared opaque 2x2 white texture lets FK's material color drive untextured parts.
        data = struct.pack("<2sIHHIIiiHHIIiiII", b"BM", 70, 0, 0, 54, 40, 2, 2,
                           1, 24, 0, 16, 0, 0, 0, 0) + (b"\xff" * 6 + b"\0\0") * 2
        extension = ".bmp"
    name = hashlib.sha256(data).hexdigest() + extension
    if not (directory / name).exists():
        (directory / name).write_bytes(data)
    return name, color


def send(context, destination=OUTPUT):
    selected = [obj for obj in context.selected_objects if obj.type == "MESH"]
    if not selected:
        raise ValueError("メッシュを選択してください")
    graph = context.evaluated_depsgraph_get()
    destination.parent.mkdir(parents=True, exist_ok=True)
    objects = []
    payload = bytearray()
    part_count = 0
    for source in selected:
        obj = source.evaluated_get(graph)
        mesh = obj.to_mesh()
        try:
            mesh.calc_loop_triangles()
            if not len(mesh.loop_triangles):
                continue
            if len(payload) + len(mesh.loop_triangles) * 3 * VERTEX.size > 128 * 1024 * 1024:
                raise ValueError("メッシュが大きすぎます。選択範囲を減らしてください")
            world = obj.matrix_world
            basis = world.to_3x3()
            normals = basis.inverted().transposed()
            mirrored = basis.determinant() < 0
            uv = mesh.uv_layers.active
            groups = {}
            for tri in mesh.loop_triangles:
                groups.setdefault(tri.material_index, []).append(tri)
            parts = []
            for slot, triangles in groups.items():
                part_count += 1
                if part_count > 256:
                    raise ValueError("マテリアルごとの描画単位は最大256個です")
                material = mesh.materials[slot] if slot < len(mesh.materials) else None
                texture, color = material_info(material, destination.parent)
                parts.append(dict(texture=texture, color=color, vertices=len(triangles) * 3))
                for tri in triangles:
                    # FK's D3D pipeline uses clockwise front faces.
                    for loop in (tri.loops if mirrored else reversed(tri.loops)):
                        p = basis @ mesh.vertices[mesh.loops[loop].vertex_index].co
                        n = (normals @ mesh.corner_normals[loop].vector).normalized()
                        u, v = uv.data[loop].uv if uv else (0.0, 0.0)
                        payload.extend(VERTEX.pack(p.x, p.z, p.y, 1, u, 1 - v, n.x, n.z, n.y))
            t = world.translation
            objects.append(dict(name=source.name, position=[t.x, t.z, t.y], parts=parts))
        finally:
            obj.to_mesh_clear()
    if not objects:
        raise ValueError("面のあるメッシュがありません")
    header = json.dumps(dict(version=1, objects=objects), ensure_ascii=False, allow_nan=False).encode()
    with tempfile.NamedTemporaryFile(dir=destination.parent, delete=False) as stream:
        temporary = Path(stream.name)
        stream.write(struct.pack("<4sI", b"FKM1", len(header)))
        stream.write(header)
        stream.write(payload)
    try:
        os.replace(temporary, destination)
    finally:
        temporary.unlink(missing_ok=True)
    return len(objects)


class FK_OT_send(bpy.types.Operator):
    bl_idname = "fk_engine.send"
    bl_label = "選択メッシュを送信"

    def execute(self, context):
        try:
            count = send(context)
        except Exception as error:
            self.report({"ERROR"}, str(error))
            return {"CANCELLED"}
        self.report({"INFO"}, f"{count} 個のメッシュを送信しました")
        return {"FINISHED"}


class FK_PT_link(bpy.types.Panel):
    bl_label = "メッシュ連携"
    bl_idname = "FK_PT_link"
    bl_space_type = "VIEW_3D"
    bl_region_type = "UI"
    bl_category = "FKEngine"

    def draw(self, context):
        self.layout.operator("fk_engine.send")
        self.layout.label(text="再送すると前回の選択一式を置換します")


if __name__ == "__main__":
    bpy.utils.register_class(FK_OT_send)
    bpy.utils.register_class(FK_PT_link)
