#include "d3d9_tess_stages.h"
#include "d3d9_tess_vs_pass.h"

#include <array>
#include <set>

namespace dxvk {

  namespace {

    using namespace dxbc_spv;

    constexpr uint32_t MaxInputControlPoints = 32u;
    constexpr uint32_t PatchControlPoints    = 3u;

    using Vec3 = std::array<ir::SsaDef, 3>;

    /* Scalar f32 arithmetic helpers */
    struct Math {
      ir::Builder& b;
      ir::Type f32 = ir::Type(ir::ScalarType::eF32);
      ir::Type boolean = ir::Type(ir::ScalarType::eBool);

      ir::SsaDef k(float v) { return b.makeConstant(v); }
      ir::SsaDef add(ir::SsaDef x, ir::SsaDef y) { return b.add(ir::Op::FAdd(f32, x, y)); }
      ir::SsaDef sub(ir::SsaDef x, ir::SsaDef y) { return b.add(ir::Op::FSub(f32, x, y)); }
      ir::SsaDef mul(ir::SsaDef x, ir::SsaDef y) { return b.add(ir::Op::FMul(f32, x, y)); }
      ir::SsaDef div(ir::SsaDef x, ir::SsaDef y) { return b.add(ir::Op::FDiv(f32, x, y)); }
      ir::SsaDef max(ir::SsaDef x, ir::SsaDef y) { return b.add(ir::Op::FMax(f32, x, y)); }
      ir::SsaDef abs(ir::SsaDef x) { return b.add(ir::Op::FAbs(f32, x)); }
      ir::SsaDef sqrt(ir::SsaDef x) { return b.add(ir::Op::FSqrt(f32, x)); }
      ir::SsaDef rsq(ir::SsaDef x) { return b.add(ir::Op::FRsq(f32, x)); }
      ir::SsaDef clamp(ir::SsaDef x, ir::SsaDef lo, ir::SsaDef hi) { return b.add(ir::Op::FClamp(f32, x, lo, hi)); }
      ir::SsaDef gt(ir::SsaDef x, ir::SsaDef y) { return b.add(ir::Op::FGt(boolean, x, y)); }
      ir::SsaDef le(ir::SsaDef x, ir::SsaDef y) { return b.add(ir::Op::FLe(boolean, x, y)); }
      ir::SsaDef select(ir::SsaDef c, ir::SsaDef t, ir::SsaDef f) { return b.add(ir::Op::Select(f32, c, t, f)); }

      Vec3 add(const Vec3& x, const Vec3& y) { return { add(x[0], y[0]), add(x[1], y[1]), add(x[2], y[2]) }; }
      Vec3 sub(const Vec3& x, const Vec3& y) { return { sub(x[0], y[0]), sub(x[1], y[1]), sub(x[2], y[2]) }; }
      Vec3 scale(const Vec3& x, ir::SsaDef s) { return { mul(x[0], s), mul(x[1], s), mul(x[2], s) }; }

      ir::SsaDef dot(const Vec3& x, const Vec3& y) {
        return add(add(mul(x[0], y[0]), mul(x[1], y[1])), mul(x[2], y[2]));
      }

      Vec3 cross(const Vec3& x, const Vec3& y) {
        return { sub(mul(x[1], y[2]), mul(x[2], y[1])),
                 sub(mul(x[2], y[0]), mul(x[0], y[2])),
                 sub(mul(x[0], y[1]), mul(x[1], y[0])) };
      }

      /* u*a + v*b + w*c */
      ir::SsaDef blend(ir::SsaDef u, ir::SsaDef v, ir::SsaDef w, ir::SsaDef a, ir::SsaDef bb, ir::SsaDef c) {
        return add(add(mul(u, a), mul(v, bb)), mul(w, c));
      }

      Vec3 blend(ir::SsaDef u, ir::SsaDef v, ir::SsaDef w, const Vec3& a, const Vec3& bb, const Vec3& c) {
        return { blend(u, v, w, a[0], bb[0], c[0]),
                 blend(u, v, w, a[1], bb[1], c[1]),
                 blend(u, v, w, a[2], bb[2], c[2]) };
      }
    };

    ir::Type varType(const D3D9TessIoVar& var) {
      return var.isPosition
        ? ir::Type(ir::ScalarType::eF32, 4u)
        : ir::Type(ir::ScalarType::eF32, var.componentCount);
    }

    bool isAugmentation(const D3D9TessIoVar& var, const char* semantic) {
      return !var.isPosition && var.semantic == semantic;
    }

    /* The position varies as a regular output between the tessellation
     * stages; give it a location no other output uses. */
    uint32_t findPositionLocation(const std::vector<D3D9TessIoVar>& outputs) {
      std::set<uint32_t> used;
      for (const auto& var : outputs) {
        if (!var.isPosition)
          used.insert(var.location);
      }

      uint32_t location = 0u;
      while (used.count(location))
        location++;
      return location;
    }

    /* Clip position as a plain varying between the tessellation stages;
     * a private name so semantic matching never confuses it with a built-in */
    constexpr const char* TessClipPosSemantic = "DXVK_TESS_CLIP";

    const char* semanticName(const D3D9TessIoVar& var) {
      return var.isPosition ? TessClipPosSemantic : var.semantic.c_str();
    }

    uint32_t semanticIndex(const D3D9TessIoVar& var) {
      return var.isPosition ? 0u : var.semanticIndex;
    }

    /* Address of component c of control point i in an arrayed variable */
    ir::SsaDef cpAddress(ir::Builder& b, const D3D9TessIoVar& var, uint32_t i, uint32_t c) {
      uint32_t count = var.isPosition ? 4u : var.componentCount;
      return count == 1u ? b.makeConstant(i) : b.makeConstant(i, c);
    }

  }


  std::vector<D3D9TessIoVar> D3D9CollectTessVertexOutputs(
    const dxbc_spv::ir::Builder&      vsBuilder) {
    using namespace dxbc_spv;

    std::vector<D3D9TessIoVar> result;
    auto [a, b] = vsBuilder.getDeclarations();

    for (auto iter = a; iter != b; iter++) {
      if (iter->getOpCode() == ir::OpCode::eDclOutputBuiltIn) {
        auto builtIn = ir::BuiltIn(iter->getOperand(iter->getFirstLiteralOperandIndex()));

        if (builtIn == ir::BuiltIn::ePosition) {
          D3D9TessIoVar var;
          var.isPosition = true;
          result.push_back(var);
        }
      } else if (iter->getOpCode() == ir::OpCode::eDclOutput) {
        uint32_t lit = iter->getFirstLiteralOperandIndex();

        D3D9TessIoVar var;
        var.location = uint32_t(iter->getOperand(lit));
        var.component = uint32_t(iter->getOperand(lit + 1u));
        var.componentCount = iter->getType().getBaseType(0u).getVectorSize();

        auto [ua, ub] = vsBuilder.getUses(iter->getDef());
        for (auto use = ua; use != ub; use++) {
          if (use->getOpCode() == ir::OpCode::eSemantic) {
            uint32_t slit = use->getFirstLiteralOperandIndex();
            var.semanticIndex = uint32_t(use->getOperand(slit));
            var.semantic = use->getLiteralString(slit + 1u);
          }
        }

        result.push_back(var);
      }
    }

    return result;
  }


  bool D3D9IsTessCompatible(
    const std::vector<D3D9TessIoVar>& outputs) {
    bool position = false, p = false, n = false, q = false;

    for (const auto& var : outputs) {
      position |= var.isPosition;
      p |= isAugmentation(var, D3D9TessSemanticObjectPos) && var.componentCount == 3u;
      n |= isAugmentation(var, D3D9TessSemanticObjectNrm) && var.componentCount == 3u;
      q |= isAugmentation(var, D3D9TessSemanticClipOffset) && var.componentCount == 4u;
    }

    return position && p && n && q;
  }


  bool D3D9BuildTessControlShader(
          dxbc_spv::ir::Builder&      builder,
    const std::vector<D3D9TessIoVar>& outputs,
    const D3D9TessConfig&             config,
    const char*                       name) {
    using namespace dxbc_spv;

    if (!D3D9IsTessCompatible(outputs))
      return false;

    auto cpFunc = builder.add(ir::Op::Function(ir::Type()));
    builder.add(ir::Op::FunctionEnd());
    auto pcFunc = builder.add(ir::Op::Function(ir::Type()));
    builder.add(ir::Op::FunctionEnd());

    auto entryPoint = builder.add(ir::Op::EntryPoint(cpFunc, pcFunc, ir::ShaderStage::eHull));
    builder.add(ir::Op::DebugName(cpFunc, "control_point"));
    builder.add(ir::Op::DebugName(pcFunc, "patch_constant"));
    builder.add(ir::Op::DebugName(entryPoint, name));

    builder.add(ir::Op::SetTessPrimitive(entryPoint, ir::PrimitiveType::eTriangles,
      config.clockwise ? ir::TessWindingOrder::eCw : ir::TessWindingOrder::eCcw,
      ir::TessPartitioning::eInteger));
    builder.add(ir::Op::SetTessControlPoints(entryPoint, PatchControlPoints, PatchControlPoints));
    builder.add(ir::Op::SetTessDomain(entryPoint, ir::PrimitiveType::eTriangles));

    const uint32_t positionLocation = findPositionLocation(outputs);

    std::vector<ir::SsaDef> inputs, cpOutputs;
    ir::SsaDef positionIn = { };

    for (const auto& var : outputs) {
      auto type = varType(var);

      auto in = var.isPosition
        ? builder.add(ir::Op::DclInputBuiltIn(ir::Type(type).addArrayDimension(MaxInputControlPoints),
            entryPoint, ir::BuiltIn::ePosition))
        : builder.add(ir::Op::DclInput(ir::Type(type).addArrayDimension(MaxInputControlPoints),
            entryPoint, var.location, var.component));
      builder.add(ir::Op::Semantic(in, semanticIndex(var), var.isPosition ? "SV_POSITION" : semanticName(var)));

      auto out = builder.add(ir::Op::DclOutput(ir::Type(type).addArrayDimension(PatchControlPoints),
        entryPoint, var.isPosition ? positionLocation : var.location, var.isPosition ? 0u : var.component));
      builder.add(ir::Op::Semantic(out, semanticIndex(var), semanticName(var)));

      if (var.isPosition)
        positionIn = in;

      inputs.push_back(in);
      cpOutputs.push_back(out);
    }

    auto cpIdDecl = builder.add(ir::Op::DclInputBuiltIn(ir::ScalarType::eU32, entryPoint, ir::BuiltIn::eTessControlPointId));
    builder.add(ir::Op::Semantic(cpIdDecl, 0u, "SV_OUTPUTCONTROLPOINTID"));

    auto outerDecl = builder.add(ir::Op::DclOutputBuiltIn(ir::Type(ir::ScalarType::eF32).addArrayDimension(4u),
      entryPoint, ir::BuiltIn::eTessFactorOuter));
    builder.add(ir::Op::Semantic(outerDecl, 0u, "SV_TESSFACTOR"));
    auto innerDecl = builder.add(ir::Op::DclOutputBuiltIn(ir::Type(ir::ScalarType::eF32).addArrayDimension(2u),
      entryPoint, ir::BuiltIn::eTessFactorInner));
    builder.add(ir::Op::Semantic(innerDecl, 0u, "SV_INSIDETESSFACTOR"));

    /* Control point phase: pass every output through */
    builder.setCursor(cpFunc);

    auto cpId = builder.add(ir::Op::InputLoad(ir::ScalarType::eU32, cpIdDecl, ir::SsaDef()));

    for (size_t i = 0u; i < outputs.size(); i++) {
      auto value = builder.add(ir::Op::InputLoad(varType(outputs[i]), inputs[i], cpId));
      builder.add(ir::Op::OutputStore(cpOutputs[i], cpId, value));
    }

    builder.add(ir::Op::Return());

    /* Patch constant phase: per-edge factors from on-screen edge length.
     * Each edge's factor depends only on its two corners, so neighbouring
     * patches always agree on shared edges. */
    builder.setCursor(pcFunc);

    Math m = { builder };
    D3D9TessIoVar posVar;
    posVar.isPosition = true;

    ir::SsaDef ndcX[3], ndcY[3], valid[3], w[3];

    for (uint32_t i = 0u; i < 3u; i++) {
      auto x = builder.add(ir::Op::InputLoad(m.f32, positionIn, cpAddress(builder, posVar, i, 0u)));
      auto y = builder.add(ir::Op::InputLoad(m.f32, positionIn, cpAddress(builder, posVar, i, 1u)));
      w[i] = builder.add(ir::Op::InputLoad(m.f32, positionIn, cpAddress(builder, posVar, i, 3u)));

      valid[i] = m.gt(w[i], m.k(1e-4f));
      auto rcpW = m.div(m.k(1.0f), m.max(w[i], m.k(1e-4f)));
      ndcX[i] = m.mul(x, rcpW);
      ndcY[i] = m.mul(y, rcpW);
    }

    auto edge = [&] (uint32_t a, uint32_t b) {
      auto dx = m.sub(ndcX[a], ndcX[b]);
      auto dy = m.sub(ndcY[a], ndcY[b]);
      auto len = m.sqrt(m.add(m.mul(dx, dx), m.mul(dy, dy)));
      auto factor = m.clamp(m.mul(len, m.k(config.segmentsPerNdc)), m.k(1.0f), m.k(config.maxFactor));
      // A corner behind the camera has no meaningful screen position
      return m.select(valid[a], m.select(valid[b], factor, m.k(1.0f)), m.k(1.0f));
    };

    // Outer factor i belongs to the edge opposite control point i
    ir::SsaDef outer[3] = { edge(1u, 2u), edge(2u, 0u), edge(0u, 1u) };
    auto inner = m.max(m.max(outer[0], outer[1]), outer[2]);

    // Discard patches entirely behind the camera
    auto behind = m.le(m.max(m.max(w[0], w[1]), w[2]), m.k(1e-4f));
    for (auto& f : outer)
      f = m.select(behind, m.k(0.0f), f);
    inner = m.select(behind, m.k(0.0f), inner);

    for (uint32_t i = 0u; i < 4u; i++)
      builder.add(ir::Op::OutputStore(outerDecl, builder.makeConstant(i), outer[i < 3u ? i : 2u]));
    for (uint32_t i = 0u; i < 2u; i++)
      builder.add(ir::Op::OutputStore(innerDecl, builder.makeConstant(i), inner));

    builder.add(ir::Op::Return());
    return true;
  }


  bool D3D9BuildTessEvaluationShader(
          dxbc_spv::ir::Builder&      builder,
    const std::vector<D3D9TessIoVar>& outputs,
    const D3D9TessConfig&             config,
    const char*                       name) {
    using namespace dxbc_spv;

    if (!D3D9IsTessCompatible(outputs))
      return false;

    auto mainFunc = builder.add(ir::Op::Function(ir::Type()));
    builder.add(ir::Op::FunctionEnd());

    auto entryPoint = builder.add(ir::Op::EntryPoint(mainFunc, ir::ShaderStage::eDomain));
    builder.add(ir::Op::DebugName(mainFunc, "main"));
    builder.add(ir::Op::DebugName(entryPoint, name));
    builder.add(ir::Op::SetTessDomain(entryPoint, ir::PrimitiveType::eTriangles));

    builder.setCursor(mainFunc);

    Math m = { builder };

    auto tessCoordDecl = builder.add(ir::Op::DclInputBuiltIn(ir::Type(ir::ScalarType::eF32, 3u),
      entryPoint, ir::BuiltIn::eTessCoord));
    builder.add(ir::Op::Semantic(tessCoordDecl, 0u, "SV_DOMAINLOCATION"));

    // tessCoord.x weights control point 0, .y point 1, .z point 2
    auto u = builder.add(ir::Op::InputLoad(m.f32, tessCoordDecl, builder.makeConstant(0u)));
    auto v = builder.add(ir::Op::InputLoad(m.f32, tessCoordDecl, builder.makeConstant(1u)));
    auto w = builder.add(ir::Op::InputLoad(m.f32, tessCoordDecl, builder.makeConstant(2u)));

    const uint32_t positionLocation = findPositionLocation(outputs);

    /* Load every corner value and blend everything except the position */
    struct Loaded {
      std::vector<std::array<ir::SsaDef, 3>> components; // [component][corner]
    };

    Loaded position, objPos, objNrm, clipQ;
    ir::SsaDef positionOut = { };

    for (const auto& var : outputs) {
      auto type = varType(var);
      uint32_t count = var.isPosition ? 4u : var.componentCount;

      auto in = builder.add(ir::Op::DclInput(ir::Type(type).addArrayDimension(PatchControlPoints),
        entryPoint, var.isPosition ? positionLocation : var.location, var.isPosition ? 0u : var.component));
      builder.add(ir::Op::Semantic(in, semanticIndex(var), semanticName(var)));

      Loaded loaded;
      for (uint32_t c = 0u; c < count; c++) {
        std::array<ir::SsaDef, 3> corners;
        for (uint32_t i = 0u; i < 3u; i++)
          corners[i] = builder.add(ir::Op::InputLoad(m.f32, in, cpAddress(builder, var, i, c)));
        loaded.components.push_back(corners);
      }

      if (var.isPosition) {
        position = loaded;
        positionOut = builder.add(ir::Op::DclOutputBuiltIn(type, entryPoint, ir::BuiltIn::ePosition));
        builder.add(ir::Op::Semantic(positionOut, 0u, "SV_POSITION"));
        continue;
      }

      if (isAugmentation(var, D3D9TessSemanticObjectPos)) { objPos = loaded; continue; }
      if (isAugmentation(var, D3D9TessSemanticObjectNrm)) { objNrm = loaded; continue; }
      if (isAugmentation(var, D3D9TessSemanticClipOffset)) { clipQ = loaded; continue; }

      auto out = builder.add(ir::Op::DclOutput(type, entryPoint, var.location, var.component));
      builder.add(ir::Op::Semantic(out, semanticIndex(var), semanticName(var)));

      for (uint32_t c = 0u; c < count; c++) {
        const auto& k = loaded.components[c];
        auto value = m.blend(u, v, w, k[0], k[1], k[2]);
        builder.add(ir::Op::OutputStore(out, count == 1u ? ir::SsaDef() : builder.makeConstant(c), value));
      }
    }

    /* PN triangle (Vlachos et al. 2001) in object space */
    auto corner = [&] (const Loaded& l, uint32_t i) {
      return Vec3 { l.components[0][i], l.components[1][i], l.components[2][i] };
    };

    Vec3 p[3], nRaw[3], n[3];

    for (uint32_t i = 0u; i < 3u; i++) {
      p[i] = corner(objPos, i);
      nRaw[i] = corner(objNrm, i);
      n[i] = m.scale(nRaw[i], m.rsq(m.max(m.dot(nRaw[i], nRaw[i]), m.k(1e-12f))));
    }

    // b_ij = (2 Pi + Pj - dot(Pj - Pi, Ni) Ni) / 3
    auto edgePoint = [&] (uint32_t i, uint32_t j) {
      auto d = m.dot(m.sub(p[j], p[i]), n[i]);
      auto sum = m.sub(m.add(m.add(p[i], p[i]), p[j]), m.scale(n[i], d));
      return m.scale(sum, m.k(1.0f / 3.0f));
    };

    Vec3 b210 = edgePoint(0u, 1u), b120 = edgePoint(1u, 0u);
    Vec3 b021 = edgePoint(1u, 2u), b012 = edgePoint(2u, 1u);
    Vec3 b102 = edgePoint(2u, 0u), b201 = edgePoint(0u, 2u);

    // b111 = E + (E - V) / 2, E = mean of edge points, V = mean of corners
    Vec3 e = m.scale(m.add(m.add(m.add(b210, b120), m.add(b021, b012)), m.add(b102, b201)), m.k(1.0f / 6.0f));
    Vec3 vMean = m.scale(m.add(m.add(p[0], p[1]), p[2]), m.k(1.0f / 3.0f));
    Vec3 b111 = m.add(e, m.scale(m.sub(e, vMean), m.k(0.5f)));

    auto uu = m.mul(u, u), vv = m.mul(v, v), ww = m.mul(w, w);
    auto three = m.k(3.0f);

    Vec3 curved = m.add(m.add(m.scale(p[0], m.mul(uu, u)), m.scale(p[1], m.mul(vv, v))), m.scale(p[2], m.mul(ww, w)));
    curved = m.add(curved, m.scale(b210, m.mul(three, m.mul(uu, v))));
    curved = m.add(curved, m.scale(b120, m.mul(three, m.mul(u, vv))));
    curved = m.add(curved, m.scale(b201, m.mul(three, m.mul(uu, w))));
    curved = m.add(curved, m.scale(b021, m.mul(three, m.mul(vv, w))));
    curved = m.add(curved, m.scale(b102, m.mul(three, m.mul(u, ww))));
    curved = m.add(curved, m.scale(b012, m.mul(three, m.mul(v, ww))));
    curved = m.add(curved, m.scale(b111, m.mul(m.k(6.0f), m.mul(u, m.mul(v, w)))));

    Vec3 flat = m.blend(u, v, w, p[0], p[1], p[2]);
    Vec3 d = m.scale(m.sub(curved, flat), m.k(config.strength));

    /* Map the object-space displacement d through the vertex shader's
     * (affine) transform A. Corners give A on e1 = P1 - P0 and e2 = P2 - P0;
     * Q gives A on the blended normal. Solve d = a e1 + b e2 + c n. */
    Vec3 e1 = m.sub(p[1], p[0]);
    Vec3 e2 = m.sub(p[2], p[0]);
    Vec3 nBlend = m.blend(u, v, w, nRaw[0], nRaw[1], nRaw[2]);

    Vec3 c1 = m.cross(e2, nBlend);
    auto det = m.dot(e1, c1);

    // Degenerate triangle or in-plane normal: no displacement
    auto scaleRef = m.mul(m.mul(m.sqrt(m.dot(e1, e1)), m.sqrt(m.dot(e2, e2))), m.sqrt(m.dot(nBlend, nBlend)));
    auto usable = m.gt(m.abs(det), m.mul(scaleRef, m.k(1e-4f)));
    auto rcpDet = m.select(usable, m.div(m.k(1.0f), m.select(usable, det, m.k(1.0f))), m.k(0.0f));

    auto ca = m.mul(m.dot(d, c1), rcpDet);
    auto cb = m.mul(m.dot(e1, m.cross(d, nBlend)), rcpDet);
    auto cc = m.mul(m.dot(e1, m.cross(e2, d)), rcpDet);

    for (uint32_t c = 0u; c < 4u; c++) {
      const auto& clip = position.components[c];
      const auto& q = clipQ.components[c];

      auto clipFlat = m.blend(u, v, w, clip[0], clip[1], clip[2]);
      auto qBlend = m.blend(u, v, w, q[0], q[1], q[2]);

      auto value = clipFlat;
      value = m.add(value, m.mul(ca, m.sub(clip[1], clip[0])));
      value = m.add(value, m.mul(cb, m.sub(clip[2], clip[0])));
      value = m.add(value, m.mul(cc, m.sub(qBlend, clipFlat)));

      builder.add(ir::Op::OutputStore(positionOut, builder.makeConstant(c), value));
    }

    builder.add(ir::Op::Return());
    return true;
  }

}
