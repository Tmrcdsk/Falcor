from falcor import *

def render_graph_ReSTIRDI():
    g = RenderGraph("ReSTIRDI")
    g.addPass(createPass("VBufferRT", {'samplePattern': 'Stratified', 'sampleCount': 16, 'useAlphaTest': True}), "VBufferRT")
    g.addPass(createPass("GBufferPass"), "GBufferPass")
    g.addPass(createPass("InitialCandidatePass"), "InitialCandidatePass")
    g.addPass(createPass("TemporalResamplingPass"), "TemporalResamplingPass")
    g.addPass(createPass("SpatialResamplingPass"), "SpatialResamplingPass")
    g.addPass(createPass("FinalShadingPass"), "FinalShadingPass")
    g.addPass(createPass("AccumulatePass", {'enabled': True, 'precisionMode': "Single"}), "AccumulatePass")
    g.addPass(createPass("ToneMapper", {'autoExposure': False, 'exposureCompensation': 0.0}), "ToneMapper")

    g.addEdge("VBufferRT.vbuffer", "GBufferPass.vbuffer")
    g.addEdge("VBufferRT.vbuffer", "InitialCandidatePass.vbuffer")
    g.addEdge("GBufferPass.posW", "InitialCandidatePass.posW")
    g.addEdge("GBufferPass.normW", "InitialCandidatePass.normW")
    g.addEdge("GBufferPass.depth", "InitialCandidatePass.depth")
    g.addEdge("GBufferPass.diffuseOpacity", "InitialCandidatePass.diffuseOpacity")
    g.addEdge("GBufferPass.specRough", "InitialCandidatePass.specRough")
    g.addEdge("GBufferPass.viewW", "InitialCandidatePass.viewW")
    g.addEdge("InitialCandidatePass.output", "TemporalResamplingPass.input")
    g.addEdge("TemporalResamplingPass.output", "SpatialResamplingPass.input")
    g.addEdge("SpatialResamplingPass.output", "FinalShadingPass.input")
    g.addEdge("FinalShadingPass.output", "AccumulatePass.input")
    g.addEdge("AccumulatePass.output", "ToneMapper.src")

    g.markOutput("VBufferRT.vbuffer")
    g.markOutput("GBufferPass.output")
    g.markOutput("GBufferPass.posW")
    g.markOutput("GBufferPass.normW")
    g.markOutput("GBufferPass.depth")
    g.markOutput("GBufferPass.diffuseOpacity")
    g.markOutput("GBufferPass.specRough")
    g.markOutput("GBufferPass.viewW")
    g.markOutput("InitialCandidatePass.output")
    g.markOutput("TemporalResamplingPass.output")
    g.markOutput("SpatialResamplingPass.output")
    g.markOutput("FinalShadingPass.output")
    g.markOutput("AccumulatePass.output")
    g.markOutput("ToneMapper.dst")
    return g

ReSTIRGraph = render_graph_ReSTIRDI()
try: m.addGraph(ReSTIRGraph)
except NameError: None

m.loadScene("../media/Arcade/Arcade.pyscene")
