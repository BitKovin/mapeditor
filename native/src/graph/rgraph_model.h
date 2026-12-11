// graph/rgraph_model -- QtNodes model over an rgraph::Document (docs/VISUAL_SCRIPTING_DESIGN.md section 18). The document stays the single source of
// truth; QtNodes only draws it. Nothing is executed here: the graph is translated to .rscript text by rgraph::Generate.
// Thread: UI thread only.
#pragma once

#include <QtNodes/internal/AbstractGraphModel.hpp>

#include <rgraph/rgraph.h>

#include <unordered_map>

namespace native::graph {

class RGraphModel : public QtNodes::AbstractGraphModel {
    Q_OBJECT
public:
    RGraphModel(rgraph::Document& doc, const rgraph::Library& lib, QObject* parent = nullptr);

    rgraph::Document& document() { return doc_; }
    const rgraph::Library& library() const { return lib_; }

    // ---- editor side -------------------------------------------------------------------------------------------------------------
    /// A palette entry as the text QtNodes passes to addNode (so its CreateCommand can put the creation on the undo stack).
    static QString encodeEntry(const rgraph::PaletteEntry& e);
    QtNodes::NodeId addPaletteNode(const rgraph::PaletteEntry& entry, QPointF pos);
    /// Replaces the whole document (new / open); emits modelReset.
    void reset();
    /// A node's props changed outside the scene (properties form): pins may have changed, wires to pins that are gone are dropped.
    void nodeChanged(const std::string& guid);
    /// Comment boxes: grows or shrinks the box by a drag delta (stored in the node's w/h properties).
    void resizeBox(QtNodes::NodeId id, QPointF delta);
    QtNodes::NodeFlags nodeFlags(QtNodes::NodeId id) const override;
    /// Collapses nodes into one Subgraph node (editor-only grouping: the nodes stay in the document and generate as before). Boundary wires
    /// show as pins of the new node. Returns the new node, or InvalidNodeId when fewer than one node was given.
    QtNodes::NodeId collapse(const std::vector<std::string>& guids);
    /// The visible node standing for `guid`: the collapsed subgraph that holds it, or the node itself.
    std::string visibleOf(const std::string& guid) const;
    /// Types of a variable changed or one was removed: refresh the nodes that use it.
    void variablesChanged();
    /// Diagnostics of the last generation, shown as a badge on the nodes.
    void setDiagnostics(const std::vector<rgraph::Diagnostic>& d);

    QtNodes::NodeId idOf(const std::string& guid) const;
    const rgraph::Node* nodeOf(QtNodes::NodeId id) const { return doc_.FindNode(guidOf(id)); }
    /// Pins of one direction in port order (the port index is the position in this list).
    std::vector<rgraph::PinInfo> pinsOf(QtNodes::NodeId id, bool input) const;
    std::string guidOf(QtNodes::NodeId id) const;

    // ---- QtNodes::AbstractGraphModel -----------------------------------------------------------------------------------------------
    QtNodes::NodeId newNodeId() override { return next_++; }
    std::unordered_set<QtNodes::NodeId> allNodeIds() const override;
    std::unordered_set<QtNodes::ConnectionId> allConnectionIds(QtNodes::NodeId nodeId) const override;
    std::unordered_set<QtNodes::ConnectionId> connections(QtNodes::NodeId nodeId, QtNodes::PortType type, QtNodes::PortIndex index) const override;
    bool connectionExists(QtNodes::ConnectionId c) const override;
    QtNodes::NodeId addNode(QString nodeType = QString()) override;
    bool connectionPossible(QtNodes::ConnectionId c) const override;
    /// Why a wire cannot be made (in plain words), "" when it can or when the pins do not exist.
    QString whyNot(QtNodes::ConnectionId c) const;
    /// The tooltip of a pin: its name and type, and the function's documentation on a call's pins.
    QString pinTip(QtNodes::NodeId id, QtNodes::PortType type, QtNodes::PortIndex index) const;
    void addConnection(QtNodes::ConnectionId c) override;
    bool nodeExists(QtNodes::NodeId id) const override { return ids_.count(id) != 0; }
    QVariant nodeData(QtNodes::NodeId id, QtNodes::NodeRole role) const override;
    bool setNodeData(QtNodes::NodeId id, QtNodes::NodeRole role, QVariant value) override;
    QVariant portData(QtNodes::NodeId id, QtNodes::PortType type, QtNodes::PortIndex index, QtNodes::PortRole role) const override;
    bool setPortData(QtNodes::NodeId, QtNodes::PortType, QtNodes::PortIndex, const QVariant&, QtNodes::PortRole) override { return false; }
    bool deleteConnection(QtNodes::ConnectionId c) override;
    bool deleteNode(QtNodes::NodeId id) override;
    QJsonObject saveNode(QtNodes::NodeId id) const override;
    void loadNode(const QJsonObject& json) override;
    bool loopsEnabled() const override { return false; }

private:
    std::vector<rgraph::PinInfo> pins(const rgraph::Node& n, bool input) const;   // exec and data pins of one direction, in port order
    bool toWire(QtNodes::ConnectionId c, rgraph::Wire& w) const;
    bool toConnection(const rgraph::Wire& w, QtNodes::ConnectionId& c) const;
    QtNodes::NodeId registerNode(const rgraph::Node& n, QtNodes::NodeId wanted);
    void dropDeadWires(const std::string& guid);
    struct Proxy { std::string member; rgraph::PinInfo pin; };
    std::vector<Proxy> proxies(const rgraph::Node& subgraph, bool input) const;   // boundary pins of a collapsed subgraph, fixed at collapse time
    void rebuildOwners();
    void showCollapsed(QtNodes::NodeId subgraph, const std::vector<std::string>& members);   // swaps the members for the subgraph node in the scene
    void removeSubgraph(QtNodes::NodeId subgraph);                                           // the opposite: ungroup, wires are kept
    std::unordered_map<std::string, std::string> owner_;   // member guid -> collapsed subgraph guid (outermost)

    rgraph::Document& doc_;
    const rgraph::Library& lib_;
    QtNodes::NodeId next_ = 0;
    std::unordered_map<QtNodes::NodeId, std::string> ids_;
    std::unordered_map<std::string, QtNodes::NodeId> guids_;
    std::unordered_map<QtNodes::NodeId, QSize> sizes_;
    std::unordered_map<std::string, std::pair<int, QString>> diag_;   // guid -> (0 ok, 1 warning, 2 error; message)
};

} // namespace native::graph
